/* Host-side ELF64 loader checks. Reserve the guest arena without replacing any
 * existing mapping. PROT_NONE catches writes to ungranted pages. Never execute
 * guest instructions here. Optional arguments are real userland ELF paths. */
#define _GNU_SOURCE
#include <assert.h>
#include <elf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../kernel/x64/elf.h"

#define RAM(addr) ((void *)(uintptr_t)((addr) + x64_offset))
#define ARENA_SIZE (X64_END - X64_BASE)
#define PAGE(addr) (((addr) - X64_BASE) / X64_PAGE)

struct X64Context x64_ctx;
unsigned x64_offset;
static unsigned char perms[ARENA_SIZE / X64_PAGE];
static unsigned resets, fail_address;

void x64_reset(void)
{
    resets++;
    memset(&x64_ctx, 0, sizeof(x64_ctx));
    memset(perms, 0, sizeof(perms));
    assert(!mprotect(RAM(X64_BASE), ARENA_SIZE, PROT_NONE));
}

int x64_map(unsigned addr, unsigned length, unsigned flags)
{
    assert(addr >= X64_BASE && addr < X64_END && length && length <= X64_END - addr);
    assert(!((addr | length) % X64_PAGE));
    assert(flags == PF_R || flags == (PF_R | PF_X) || flags == (PF_R | PF_W));
    if (addr == fail_address) return 0;
    for (unsigned i = PAGE(addr); i < PAGE(addr + length); i++) {
        assert(perms[i] == 0);
        perms[i] = flags;
    }
    /* Supervisor writes to read-only user pages are allowed during loading. */
    assert(!mprotect(RAM(addr), length, PROT_READ | PROT_WRITE));
    memset(RAM(addr), 0xcd, length);
    return 1;
}

static const char *args[] = {"/bin/wc", "a file.txt"};
static struct elf64_image image;
static struct test_file {
    Elf64_Ehdr h;
    Elf64_Phdr ph[3];
    unsigned char payload[4096];
} file;

static void init_file(void)
{
    file = (struct test_file){
        .h = {
            .e_ident = {0x7f, 'E', 'L', 'F', ELFCLASS64, ELFDATA2LSB, EV_CURRENT},
            .e_type = ET_EXEC, .e_machine = EM_X86_64, .e_version = EV_CURRENT,
            .e_entry = X64_BASE + 0x100, .e_phoff = sizeof(Elf64_Ehdr),
            .e_ehsize = sizeof(Elf64_Ehdr), .e_phentsize = sizeof(Elf64_Phdr), .e_phnum = 3
        },
        .ph = {
            {PT_LOAD, PF_R | PF_X, 0, X64_BASE, 0, 384, 0x502, X64_PAGE},
            {PT_LOAD, PF_R | PF_W, 0x1009, X64_BASE + 0x3009, 0, 4, X64_PAGE, X64_PAGE},
            {PT_LOAD, PF_R, 0x3000, X64_BASE + 0x6000, 0, 0, 24, X64_PAGE},
        }
    };
    memset(file.payload, 0xa5, sizeof(file.payload));
}

static void check_clear(unsigned start, unsigned end)
{
    for (unsigned i = start; i < end; i++) assert(*(unsigned char *)RAM(i) == 0);
}

static void check_load(void)
{
    init_file();
    assert(elf64_load(&image, &file, sizeof(file), 2, args));
    assert(!image.error && image.entry == file.h.e_entry && image.entry == x64_ctx.rip);
    assert(image.stack == x64_ctx.rsp && !(image.stack % 16));
    assert(image.brk == X64_BASE + 0x7000);
    assert(perms[0] == (PF_R | PF_X) && !perms[1] && !perms[2]);
    assert(perms[3] == (PF_R | PF_W) && perms[4] == perms[3]);
    assert(!perms[5] && perms[6] == PF_R && !perms[7]);
    assert(!perms[PAGE(ELF64_HEAP_END)]);
    for (unsigned i = PAGE(ELF64_STACK_BASE); i < sizeof(perms); i++)
        assert(perms[i] == (PF_R | PF_W));
    assert(!memcmp(RAM(X64_BASE), &file, 384));
    check_clear(X64_BASE + 384, X64_BASE + X64_PAGE);
    check_clear(X64_BASE + 0x3000, X64_BASE + 0x3009);
    assert(!memcmp(RAM(X64_BASE + 0x3009), (unsigned char *)&file + 0x1009, 4));
    check_clear(X64_BASE + 0x300d, X64_BASE + 0x5000);
    check_clear(X64_BASE + 0x6000, X64_BASE + 0x7000);
    check_clear(ELF64_STACK_BASE, image.stack);

    uint64_t *stack = RAM(image.stack);
    assert(stack[0] == 2 && !stack[3] && !stack[4]);
    for (unsigned i = 0; i < 2; i++) {
        assert(stack[i+1] > image.stack && stack[i+1] < X64_END);
        assert(!strcmp(RAM(stack[i+1]), args[i]));
    }
    uint64_t auxv[] = {
        AT_PHDR, X64_BASE + file.h.e_phoff, AT_PHENT, sizeof(Elf64_Phdr), AT_PHNUM, 3,
        AT_PAGESZ, X64_PAGE, AT_ENTRY, image.entry, AT_EXECFN, stack[1], AT_NULL, 0
    };
    assert(!memcmp(stack + 5, auxv, sizeof(auxv)));

    /* Header table outside mapped bytes, unaligned kernel buffer. */
    file.ph[0].p_offset = 0x100;
    file.ph[0].p_vaddr = file.h.e_entry;
    unsigned char buffer[sizeof(file) + 1];
    memcpy(buffer + 1, &file, sizeof(file));
    assert(elf64_load(&image, buffer + 1, sizeof(file), 2, args));
    stack = RAM(image.stack);
    assert(stack[5] == AT_PAGESZ && stack[11] == AT_NULL);
    check_clear(X64_BASE, X64_BASE + 0x100);

    /* A load may end at the heap ceiling without mapping the guard. */
    init_file();
    file.ph[2].p_vaddr = ELF64_HEAP_END - X64_PAGE;
    file.ph[2].p_memsz = X64_PAGE;
    assert(elf64_load(&image, &file, sizeof(file), 2, args));
    assert(image.brk == ELF64_HEAP_END && !perms[PAGE(ELF64_HEAP_END)]);
}

static void reject(unsigned length, unsigned argc, const char *const argv[])
{
    unsigned before = resets;
    assert(!elf64_load(&image, &file, length, argc, argv));
    assert(image.error && *image.error && !image.entry && !image.stack && !image.brk);
    assert(resets == before);
}

#define INVALID(field, value) do { \
    init_file(); file.field = (value); reject(sizeof(file), 2, args); \
} while (0)

static void check_invalid(void)
{
    init_file();
    for (unsigned n = 0; n < 0x100d; n++) reject(n, 2, args);
    INVALID(h.e_ident[0], 0);
    INVALID(h.e_ident[4], ELFCLASS32);
    INVALID(h.e_ident[5], ELFDATA2MSB);
    INVALID(h.e_version, 0);
    INVALID(h.e_type, ET_DYN);
    INVALID(h.e_machine, EM_386);
    INVALID(h.e_ehsize, 0);
    INVALID(h.e_phoff, 0);
    INVALID(h.e_phoff, UINT64_MAX - 32);
    INVALID(h.e_phoff, (1ull << 32) + sizeof(Elf64_Ehdr));
    INVALID(h.e_phentsize, 1);
    INVALID(h.e_phnum, 0);
    INVALID(h.e_phnum, UINT16_MAX);
    INVALID(h.e_entry, (1ull << 32) + X64_BASE);
    INVALID(h.e_entry, X64_BASE + 384); /* executable segment, zero fill */
    INVALID(h.e_entry, X64_BASE + 0x3009);
    INVALID(ph[2].p_type, PT_DYNAMIC);
    INVALID(ph[2].p_type, PT_INTERP);
    INVALID(ph[2].p_type, PT_TLS);
    init_file();
    file.ph[2].p_type = PT_GNU_STACK;
    file.ph[2].p_flags = PF_R | PF_W | PF_X;
    reject(sizeof(file), 2, args);
    INVALID(ph[0].p_flags, PF_X);
    INVALID(ph[0].p_flags, PF_R | PF_W | PF_X);
    INVALID(ph[1].p_flags, PF_R | 8);
    INVALID(ph[1].p_memsz, 3);
    INVALID(ph[1].p_memsz, UINT64_MAX);
    INVALID(ph[1].p_offset, UINT64_MAX - 2);
    INVALID(ph[1].p_offset, (1ull << 32) + 0x1009);
    INVALID(ph[1].p_filesz, UINT64_MAX);
    INVALID(ph[0].p_vaddr, X64_ARENA);
    INVALID(ph[2].p_vaddr, (1ull << 32) + X64_BASE + 0x6000);
    INVALID(ph[2].p_vaddr, ELF64_HEAP_END);
    INVALID(ph[2].p_vaddr, ELF64_STACK_BASE);
    INVALID(ph[2].p_vaddr, X64_BASE + 0x4000); /* shared final page */
    INVALID(ph[1].p_align, 3);
    INVALID(ph[1].p_align, 0x4000);
    INVALID(ph[1].p_offset, 0x1008);
}

static void check_args_and_failure(void)
{
    init_file();
    reject(sizeof(file), 0, args);
    reject(sizeof(file), 1, NULL);
    reject(sizeof(file), ELF64_MAX_ARGS + 1, args);
    const char *bad[] = {"ok", NULL};
    reject(sizeof(file), 2, bad);
    char huge[ELF64_ARG_BYTES + 1];
    memset(huge, 'x', sizeof(huge));
    huge[sizeof(huge) - 1] = 0;
    const char *many[ELF64_MAX_ARGS] = {huge};
    reject(sizeof(file), 1, many);
    huge[ELF64_ARG_BYTES - 1] = 0;
    assert(elf64_load(&image, &file, sizeof(file), 1, many));
    many[1] = "";
    reject(sizeof(file), 2, many);
    for (unsigned i = 0; i < ELF64_MAX_ARGS; i++) many[i] = "a";
    assert(elf64_load(&image, &file, sizeof(file), ELF64_MAX_ARGS, many));

    fail_address = ELF64_STACK_BASE;
    assert(!elf64_load(&image, &file, sizeof(file), 1, args));
    assert(image.error && !x64_ctx.rip && !x64_ctx.rsp);
    for (unsigned i = 0; i < sizeof(perms); i++) assert(!perms[i]);
    fail_address = 0;
    assert(elf64_load(&image, &file, sizeof(file), 1, args));
}

static void check_binary(const char *path)
{
    FILE *source = fopen(path, "rb");
    assert(source && !fseek(source, 0, SEEK_END));
    long length = ftell(source);
    assert(length > 0 && length <= UINT32_MAX);
    rewind(source);
    void *data = malloc(length);
    assert(data && fread(data, 1, length, source) == (size_t)length);
    fclose(source);
    if (!elf64_load(&image, data, length, 1, &path)) {
        fprintf(stderr, "%s: %s\n", path, image.error);
        exit(1);
    }
    assert(perms[PAGE(image.entry)] == (PF_R | PF_X));
    printf("Loaded %s at %#x, stack %#x, brk %#x\n", path, image.entry, image.stack, image.brk);
    free(data);
}

int main(int argc, char **argv)
{
    assert(mmap(RAM(X64_BASE), ARENA_SIZE, PROT_NONE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == RAM(X64_BASE));
    check_load();
    check_invalid();
    check_args_and_failure();

    /* Keep the first process in place. Forbid all access to its backing
     * while loading the second process at identical virtual addresses. */
    unsigned first_sp = image.stack;
    unsigned char *bss = RAM(X64_BASE + 0x300d);
    *bss = 0x42;
    assert(!mprotect(RAM(X64_BASE), ARENA_SIZE, PROT_NONE));
    x64_offset = X64_SLOT_STRIDE;
    assert(mmap(RAM(X64_BASE), ARENA_SIZE, PROT_NONE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == RAM(X64_BASE));
    check_load();
    check_args_and_failure();
    assert(image.stack == first_sp);
    for (int i = 1; i < argc; i++) check_binary(argv[i]);
    assert(!munmap(RAM(X64_BASE), ARENA_SIZE));
    x64_offset = 0;
    assert(!mprotect(RAM(X64_BASE), ARENA_SIZE, PROT_READ));
    assert(*bss == 0x42);
    uint64_t *stack = RAM(first_sp);
    assert(stack[0] == 1 && !strcmp(RAM(stack[1]), args[0]));
    assert(!munmap(RAM(X64_BASE), ARENA_SIZE));
    puts("ELF64 loader checks passed");
    return 0;
}
