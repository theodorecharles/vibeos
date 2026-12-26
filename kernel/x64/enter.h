#ifndef VIBEOS_X64_ENTER_H
#define VIBEOS_X64_ENTER_H

/* Both tasks use the same virtual addresses and independent physical RAM.
 * Check [X64_ARENA + offset, X64_END + offset) against E820 before reset. */
#define X64_ARENA 0x08000000u
#define X64_BASE  0x08200000u
#define X64_END   0x0c000000u
#define X64_SLOT_STRIDE 0x05000000u
#define X64_PAGE  4096u
#define X64_READ  4u
#define X64_WRITE 2u
#define X64_EXEC  1u

/* Field order is also used by enter.asm. SIMD state lives in supervisor
 * memory outside this structure. x64_reset initializes both contexts. */
struct X64Context {
    unsigned long long rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    unsigned long long r8, r9, r10, r11, r12, r13, r14, r15;
    unsigned long long rip, rflags, error, cr2;
};
extern struct X64Context x64_ctx;

/* Select slot 0 (default) or 1 between dispatches with paging disabled.
 * Kernel access to validated user memory is at virtual address + x64_offset. */
extern unsigned x64_offset;
void x64_select(unsigned slot);

/* Check after installing the kernel TSS and IRQ handlers. */
int x64_available(void);
void x64_reset(void);
/* Page-aligned virtual mappings, flags use ELF PF_R | PF_W | PF_X bits.
 * W+X and remapping are rejected. The caller initializes newly mapped RAM. */
int x64_map(unsigned addr, unsigned length, unsigned flags);
int x64_access(unsigned addr, unsigned length, unsigned flags);

/* Enter or resume ring 3. Returns the trap vector after capturing x64_ctx.
 * IRQ0 is serviced here and yields to the desktop. System call dispatch and
 * handling of faults (vectors below 32) are the caller's responsibility. */
#define X64_TIMER   32u
#define X64_SYSCALL 128u
unsigned x64_enter(void);

#endif
