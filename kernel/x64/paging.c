#include "enter.h"

/* Only the VibeOS kernel, its stack and explicitly granted user pages are
 * mapped. The tables themselves are outside all three ranges. VibeOS
 * accesses them between dispatches with paging off. */
typedef unsigned long long pte_t;
#define LARGE_PAGE (2u * 1024 * 1024)
#define PML4 ((pte_t *)(X64_ARENA + x64_offset))
#define PDPT (PML4 + 512)
#define PD   (PML4 + 2 * 512)
#define PT   (PML4 + 3 * 512)
#define USER_PAGES ((X64_END - X64_BASE) / X64_PAGE)
#define VALID 1u
#define RW 2u
#define USER 4u
#define LARGE 0x80u
#define NX (1ull << 63)
#define TABLE_FLAGS (VALID | RW | USER)

_Static_assert(X64_ARENA + X64_PAGE * 3 + USER_PAGES * sizeof(pte_t) <= X64_BASE,
               "user memory overlaps translation tables");
_Static_assert(X64_BASE % LARGE_PAGE == 0 && X64_END % LARGE_PAGE == 0 &&
               X64_END <= LARGE_PAGE * 512, "user page directory bounds");
_Static_assert(sizeof(struct X64Context) == 160, "enter.asm layout");
_Static_assert(X64_SLOT_STRIDE >= X64_END - X64_ARENA &&
               X64_SLOT_STRIDE % X64_PAGE == 0, "slot allocation");

struct X64Context x64_ctx;
unsigned x64_offset;
static unsigned fp_state[2][128] __attribute__((aligned(16)));
unsigned *x64_user_fp = fp_state[0];

/* Every trap saves GPRs to x64_ctx and SIMD registers directly to the
 * selected FXSAVE area. Only the GPRs need copying when switching slots.
 * No user physical memory is touched until reset, map or dispatch. */
void x64_select(unsigned slot)
{
    static struct X64Context saved[2];
    static unsigned active;
    if (slot > 1 || slot == active) return;
    saved[active] = x64_ctx;
    active = slot;
    x64_ctx = saved[slot];
    x64_user_fp = fp_state[slot];
    x64_offset = slot * X64_SLOT_STRIDE;
}

/* The long-mode GDT retains CS=8 and DS=16 for the compatibility thunk.
 * User code cannot switch to any 32-bit code selector. A private interrupt
 * stack is used even for exceptions on the final IRETQ. */
static unsigned char trap_stack[4096] __attribute__((aligned(16)));
static unsigned tss[26] __attribute__((aligned(16)));
static unsigned long long idt[129][2] __attribute__((aligned(16)));
unsigned long long x64_gdt[8] __attribute__((aligned(16))) = {
    0, 0x00cf9a000000ffffull, 0x00cf92000000ffffull,
    0x00af9a000000ffffull, 0x00affa000000ffffull, 0x00cff2000000ffffull
};
struct descriptor {
    unsigned short limit;
    unsigned base;
} __attribute__((packed));
const struct descriptor x64_gdtr = { sizeof(x64_gdt) - 1, (unsigned)x64_gdt };
const struct descriptor x64_idtr = { sizeof(idt) - 1, (unsigned)idt };
extern const unsigned x64_vectors[34];

static void gate(unsigned vector, unsigned addr, unsigned attr)
{
    idt[vector][0] = (addr & 0xffffu) | (0x18ull << 16) | (1ull << 32) |
                     ((unsigned long long)attr << 40) |
                     ((unsigned long long)(addr >> 16) << 48);
}

void x64_reset(void)
{
    x64_ctx = (struct X64Context){.rflags = 0x202};
    for (unsigned i = 0; i < 128; ++i) x64_user_fp[i] = 0;
    x64_user_fp[0] = 0x37f;  /* x87 control word and empty register tags */
    x64_user_fp[6] = 0x1f80; /* default MXCSR */

    for (unsigned i = 0; i < 3 * 512 + USER_PAGES; ++i) PML4[i] = 0;
    PML4[0] = (unsigned)PDPT | TABLE_FLAGS;
    PDPT[0] = (unsigned)PD | TABLE_FLAGS;
    /* The linker keeps the kernel below 8 MiB. Stage 2 places its stack
     * in 28-32 MiB. Neither region has the user flag, even at CPL0. */
    for (unsigned i = 0; i < 4; i++)
        PD[i] = (i * LARGE_PAGE) | VALID | RW | LARGE;
    for (unsigned i = 14; i < 16; i++)
        PD[i] = (i * LARGE_PAGE) | VALID | RW | LARGE | NX;
    for (unsigned i = 0; i < USER_PAGES / 512; i++)
        PD[X64_BASE / LARGE_PAGE + i] = (unsigned)&PT[i * 512] | TABLE_FLAGS;

    unsigned stack = (unsigned)trap_stack + sizeof(trap_stack);
    tss[1] = stack; /* RSP0 */
    tss[9] = stack; /* IST1 */
    tss[25] = sizeof(tss) << 16; /* I/O privilege bitmap outside TSS */
    unsigned long long base = (unsigned)tss;
    x64_gdt[6] = (sizeof(tss) - 1) | ((base & 0xffffffu) << 16) |
                 (0x89ull << 40) | ((base >> 24) << 56);
    for (unsigned i = 0; i <= X64_TIMER; ++i) gate(i, x64_vectors[i], 0x8e);
    gate(X64_SYSCALL, x64_vectors[33], 0xee);
}

static int valid(unsigned addr, unsigned length)
{
    return addr >= X64_BASE && addr < X64_END && length && length <= X64_END - addr;
}

int x64_map(unsigned addr, unsigned length, unsigned flags)
{
    if (!valid(addr, length) || ((addr | length) & (X64_PAGE - 1))) return 0;
    if (flags != X64_READ && flags != (X64_READ | X64_EXEC) &&
        flags != (X64_READ | X64_WRITE)) return 0;
    unsigned start = (addr - X64_BASE) / X64_PAGE;
    unsigned end = start + length / X64_PAGE;
    /* Check first so a conflicting segment never partially changes the map. */
    for (unsigned i = start; i < end; i++) if (PT[i] & VALID) return 0;
    pte_t mode = VALID | USER | ((flags & X64_WRITE) ? RW : 0) |
                 ((flags & X64_EXEC) ? 0 : NX);
    for (unsigned i = start; i < end; i++) {
        PT[i] = (addr + x64_offset) | mode;
        addr += X64_PAGE;
    }
    return 1;
}

int x64_access(unsigned addr, unsigned length, unsigned flags)
{
    if (!valid(addr, length) || (flags & ~7u)) return 0;
    unsigned start = (addr - X64_BASE) / X64_PAGE;
    unsigned last = (addr - X64_BASE + length - 1) / X64_PAGE;
    unsigned needed = VALID | USER | ((flags & X64_WRITE) ? RW : 0);
    for (unsigned i = start; i <= last; ++i) {
        if ((PT[i] & needed) != needed || ((flags & X64_EXEC) && (PT[i] & NX))) return 0;
    }
    return 1;
}
