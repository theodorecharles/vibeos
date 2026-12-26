/* Freestanding ELF64 process loader for the i386 kernel. All file offsets,
 * lengths and user pointers are checked at full width before narrowing. */
#include "elf.h"

typedef unsigned long long Word;

struct __attribute__((packed, may_alias)) Header {
    unsigned char ident[16];
    unsigned short type, machine;
    unsigned version;
    Word entry, phoff, shoff;
    unsigned flags;
    unsigned short ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};

struct __attribute__((packed, may_alias)) Program {
    unsigned type, flags;
    Word offset, vaddr, paddr, filesz, memsz, align;
};

enum {
    ET_EXEC = 2, EM_X86_64 = 62, PT_LOAD = 1, PT_DYNAMIC = 2, PT_INTERP = 3,
    PT_TLS = 7, PT_GNU_STACK = 0x6474e551, MAX_PHDRS = 128,
    AT_NULL = 0, AT_PHDR = 3, AT_PHENT = 4, AT_PHNUM = 5,
    AT_PAGESZ = 6, AT_ENTRY = 9, AT_EXECFN = 31
};

_Static_assert(sizeof(struct Header) == 64 && sizeof(struct Program) == 56,
               "unexpected ELF64 record sizes");

static unsigned page_down(unsigned a) { return a & ~(X64_PAGE - 1u); }
static unsigned page_up(unsigned a) { return page_down(a + X64_PAGE - 1u); }

/* Only the kernel's writes need physical addresses. Each process sees the
 * same virtual layout, including its embedded argv and auxiliary pointers. */
static void *ram(unsigned address)
{
    return (void *)(__UINTPTR_TYPE__)(address + x64_offset);
}

static void copy(void *dst, const void *src, unsigned count)
{
    __asm__ volatile("rep movsb" : "+D"(dst), "+S"(src), "+c"(count) : : "memory");
}

/* Clear every exposed byte, including page padding, BSS and the old stack.
 * These writes happen in supervisor mode with user paging disabled. */
static int map_clean(unsigned start, unsigned end, unsigned flags)
{
    if (!x64_map(start, end - start, flags)) return 0;
    void *dst = ram(start);
    unsigned words = (end - start) / 4;
    __asm__ volatile("rep stosl" : "+D"(dst), "+c"(words) : "a"(0) : "memory");
    return 1;
}

static const char *check_header(const struct Header *h, unsigned length)
{
    if (!h || length < sizeof(*h)) return "Truncated ELF64 header";
    const unsigned char *id = h->ident;
    if (id[0] != 0x7f || id[1] != 'E' || id[2] != 'L' || id[3] != 'F' ||
        id[4] != 2 || id[5] != 1 || id[6] != 1 || h->version != 1 ||
        h->machine != EM_X86_64 || h->type != ET_EXEC || h->ehsize != sizeof(*h))
        return "Expected a static ELF64 x86-64 executable";
    if (!h->phnum || h->phnum > MAX_PHDRS || h->phentsize != sizeof(struct Program) ||
        h->phoff < sizeof(*h) || h->phoff > length ||
        h->phnum * sizeof(struct Program) > length - h->phoff)
        return "Invalid ELF program header table";
    return 0;
}

/* PT_LOAD entries are ordered by virtual address. Requiring disjoint pages
 * allows us to give each segment exactly its requested protections. */
static const char *check_segments(const struct Header *h, const struct Program *ph,
                                  unsigned length, unsigned *brk, unsigned *phdr)
{
    unsigned next = X64_BASE;
    int executable = 0;
    for (unsigned i = 0; i < h->phnum; i++) {
        const struct Program *p = &ph[i];
        if (p->type == PT_DYNAMIC || p->type == PT_INTERP || p->type == PT_TLS)
            return "Dynamic linking and TLS are unsupported";
        if (p->type == PT_GNU_STACK && (p->flags & X64_EXEC))
            return "Executable stack refused";
        if (p->type != PT_LOAD || (!p->memsz && !p->filesz)) continue;
        if (!(p->flags & X64_READ) || (p->flags & ~(X64_READ | X64_WRITE | X64_EXEC)) ||
            ((p->flags & X64_WRITE) && (p->flags & X64_EXEC)))
            return "Unsafe ELF segment permissions";
        /* A pure BSS segment may have p_offset beyond EOF. */
        if (p->filesz > p->memsz ||
            (p->filesz && (p->offset > length || p->filesz > length - p->offset)))
            return "Invalid ELF file range";
        if (p->vaddr < next || p->vaddr >= ELF64_HEAP_END ||
            p->memsz > ELF64_HEAP_END - p->vaddr)
            return "Overlapping or out-of-range ELF segment";
        /* p_align is zero or a power of two. The file offset and virtual
         * address must be congruent at both ELF and hardware alignment. */
        Word align = p->align;
        if (align && (align & (align - 1))) return "Invalid ELF segment alignment";
        if (align < X64_PAGE) align = X64_PAGE;
        if ((p->vaddr ^ p->offset) & (align - 1))
            return "Invalid ELF segment alignment";
        next = page_up(p->vaddr + p->memsz);
        if ((p->flags & X64_EXEC) && h->entry >= p->vaddr && h->entry < p->vaddr + p->filesz)
            executable = 1;
        /* Advertise a program header table only if it is actually mapped. */
        if (!*phdr && p->offset <= h->phoff &&
            h->phoff + h->phnum * sizeof(*p) <= p->offset + p->filesz)
            *phdr = p->vaddr + (h->phoff - p->offset);
    }
    if (!executable) return "ELF entry is outside executable file bytes";
    *brk = next;
    return 0;
}

static unsigned setup_stack(unsigned entry, unsigned phdr, unsigned phnum,
                            unsigned argc, const char *const argv[], const unsigned sizes[])
{
    /* AMD64 process entry: argc, argv[], NULL, empty envp, auxiliary vector.
     * Leave RSP 16-byte aligned. No return address is pushed at entry. */
    unsigned strings = X64_END;
    for (unsigned i = 0; i < argc; i++) strings -= sizes[i];
    unsigned words = 1 + argc + 2 + 2 * (phdr ? 7 : 4);
    unsigned sp = (strings - words * sizeof(Word)) & ~15u;
    Word *out = ram(sp);
    *out++ = argc;
    unsigned dest = strings;
    for (unsigned i = 0; i < argc; i++) {
        *out++ = dest;
        copy(ram(dest), argv[i], sizes[i]);
        dest += sizes[i];
    }
    *out++ = 0;
    *out++ = 0;
    if (phdr) {
        *out++ = AT_PHDR;   *out++ = phdr;
        *out++ = AT_PHENT;  *out++ = sizeof(struct Program);
        *out++ = AT_PHNUM;  *out++ = phnum;
    }
    *out++ = AT_PAGESZ; *out++ = X64_PAGE;
    *out++ = AT_ENTRY;  *out++ = entry;
    *out++ = AT_EXECFN; *out++ = strings;
    *out++ = AT_NULL;   *out = 0;
    return sp;
}

int elf64_load(struct elf64_image *image, const void *data, unsigned length,
               unsigned argc, const char *const argv[])
{
    const unsigned char *bytes = data;
    const struct Header *h = data;
    *image = (struct elf64_image){0};
    image->error = check_header(h, length);
    if (image->error) return 0;
    const struct Program *ph = (const void *)(bytes + (unsigned)h->phoff);
    unsigned phdr = 0, brk;
    image->error = check_segments(h, ph, length, &brk, &phdr);
    if (image->error) return 0;

    unsigned sizes[ELF64_MAX_ARGS], left = ELF64_ARG_BYTES;
    if (!argc || argc > ELF64_MAX_ARGS || !argv) goto invalid_args;
    for (unsigned i = 0; i < argc; i++) {
        if (!argv[i]) goto invalid_args;
        unsigned n = 0;
        while (n < left && argv[i][n]) n++;
        if (n == left) goto invalid_args;
        sizes[i] = n + 1;
        left -= sizes[i];
    }

    /* Validate all headers and arguments before touching the address space. */
    x64_reset();
    for (unsigned i = 0; i < h->phnum; i++) {
        const struct Program *p = &ph[i];
        if (p->type != PT_LOAD || !p->memsz) continue;
        if (!map_clean(page_down(p->vaddr), page_up(p->vaddr + p->memsz), p->flags))
            goto map_failed;
        if (p->filesz) copy(ram(p->vaddr), bytes + (unsigned)p->offset, p->filesz);
    }
    if (!map_clean(ELF64_STACK_BASE, X64_END, X64_READ | X64_WRITE)) goto map_failed;
    image->stack = setup_stack(h->entry, phdr, h->phnum, argc, argv, sizes);
    image->entry = h->entry;
    image->brk = brk;
    x64_ctx.rip = image->entry;
    x64_ctx.rsp = image->stack;
    return 1;

invalid_args:
    image->error = "Invalid or excessive arguments";
    return 0;
map_failed:
    x64_reset();
    image->error = "Could not map ELF address space";
    return 0;
}
