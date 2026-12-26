#ifndef VIBE_LANG_BACKEND_H
#define VIBE_LANG_BACKEND_H

/* The checked Vibe translation and VibeCC share one native emitter. Only
 * the Vibe compiler sees these private intrinsics. No generated source or
 * runtime library needs to be installed in the guest. */
struct token;
static int lang_invoke(struct token id);
static void lang_emit_runtime(void);
#include "../cc.c"

/* Like the base runtime, this block must remain position independent.
 * Calls use the emitter's private calling convention (push arguments left
 * to right, pop them with RET imm16, return a 32-bit result in EAX).
 * R12D tracks ordinary function depth. R13D holds the number of live
 * buffer allocations, and R14 points to their private address table.
 *
 * Each Buffer is a 1-based opaque handle. On first use allocate 16,384
 * slots, enough for every possible allocation in the 62 MiB guest arena.
 * Pages are zero-filled by VIBE_ALLOC and reclaimed on process exit.
 * The length prefix and every element are 32 bits. */
extern const unsigned char vl_start[], vl_end[], vl_new[], vl_len[], vl_get[], vl_set[];
extern const unsigned char vl_bool[], vl_rect[], vl_circle[], vl_text[], vl_clear[];
__asm__(
    ".pushsection .rodata.vibelang,\"a\",@progbits\n"
    "vl_start:\n"
    "vl_new:\n"
    "mov 8(%rsp),%ebx; lea -1(%rbx),%ecx; cmp $4095,%ecx; ja .Lvl_bad_length\n"
    "cmp $16384,%r13d; jae .Lvl_no_memory\n"
    "test %r13d,%r13d; jnz 1f\n"
    "mov $65536,%edi; call .Lvl_alloc; mov %eax,%r14d\n"
    "1: lea 4(,%rbx,4),%edi; call .Lvl_alloc\n"
    "mov %ebx,(%rax); mov %eax,(%r14,%r13,4)\n"
    "inc %r13d; mov %r13d,%eax; ret $8\n"
    ".Lvl_alloc:\n"
    "mov $" STRINGIFY(VIBE_ALLOC) ",%eax; int $0x80; test %eax,%eax; jle .Lvl_no_memory; ret\n"

    /* Check before consulting the table, including for a handle of zero.
     * Unsigned comparisons also reject negative indices. */
    ".Lvl_address:\n"
    "dec %eax; cmp %r13d,%eax; jae .Lvl_bad_handle\n"
    "mov (%r14,%rax,4),%eax; ret\n"
    "vl_len:\n"
    "mov 8(%rsp),%eax; call .Lvl_address; mov (%rax),%eax; ret $8\n"
    ".Lvl_element:\n"
    "call .Lvl_address; cmp (%rax),%ecx; jae .Lvl_bad_index\n"
    "lea 4(%rax,%rcx,4),%rax; ret\n"
    "vl_get:\n"
    "mov 16(%rsp),%eax; mov 8(%rsp),%ecx; call .Lvl_element\n"
    "mov (%rax),%eax; ret $16\n"
    "vl_set:\n"
    "mov 24(%rsp),%eax; mov 16(%rsp),%ecx; call .Lvl_element\n"
    "mov 8(%rsp),%edx; mov %edx,(%rax); xor %eax,%eax; ret $24\n"

    "vl_bool:\n"
    "cmpl $0,8(%rsp); jz 1f\n"
    "lea .Lvl_true(%rip),%rsi; mov $4,%edx; jmp 2f\n"
    "1: lea .Lvl_false(%rip),%rsi; mov $5,%edx\n"
    "2: mov $1,%edi; mov $" STRINGIFY(VIBE_WRITE) ",%eax; int $0x80\n"
    "xor %eax,%eax; ret $8\n"
    ".Lvl_true: .ascii \"true\"\n"
    ".Lvl_false: .ascii \"false\"\n"

    /* RGB is the last argument. Set it after evaluating all arguments and
     * before drawing. A failed color selection must not reuse old ink. */
    ".Lvl_color:\n"
    "mov 16(%rsp),%esi; mov $" STRINGIFY(VIBE_CANVAS_COLOR) ",%edi\n"
    "mov $" STRINGIFY(VIBE_CANVAS) ",%eax; int $0x80; test %eax,%eax; ret\n"
    "vl_clear:\n"
    "call .Lvl_color; js 1f\n"
    "xor %esi,%esi; xor %edx,%edx; mov $((360<<16)|640),%ecx\n"
    "mov $" STRINGIFY(VIBE_CANVAS_RECT) ",%edi; mov $" STRINGIFY(VIBE_CANVAS) ",%eax; int $0x80\n"
    "1: ret $8\n"
    "vl_rect:\n"
    "call .Lvl_color; js 1f\n"
    "mov 24(%rsp),%ecx; mov 16(%rsp),%edx\n"
    "mov %ecx,%eax; or %edx,%eax; shr $16,%eax; jnz 2f\n"
    "shl $16,%edx; or %edx,%ecx; mov 40(%rsp),%esi; mov 32(%rsp),%edx\n"
    "mov $" STRINGIFY(VIBE_CANVAS_RECT) ",%edi; mov $" STRINGIFY(VIBE_CANVAS) ",%eax; int $0x80\n"
    "1: ret $40\n"
    "2: mov $-" STRINGIFY(VIBE_EINVAL) ",%eax; ret $40\n"
    "vl_circle:\n"
    "call .Lvl_color; js 1f; mov $" STRINGIFY(VIBE_CANVAS_CIRCLE) ",%edi; jmp 2f\n"
    "vl_text:\n"
    "call .Lvl_color; js 1f; mov $" STRINGIFY(VIBE_CANVAS_TEXT) ",%edi\n"
    "2: mov 32(%rsp),%esi; mov 24(%rsp),%edx; mov 16(%rsp),%ecx\n"
    "mov $" STRINGIFY(VIBE_CANVAS) ",%eax; int $0x80\n"
    "1: ret $32\n"

    ".Lvl_bad_length:\n"
    "lea 1f(%rip),%rsi; mov $(2f-1f),%edx; jmp .Lvl_abort\n"
    "1: .ascii \"vibe: runtime error: invalid Buffer length\\n\"\n2:\n"
    ".Lvl_bad_handle:\n"
    "lea 1f(%rip),%rsi; mov $(2f-1f),%edx; jmp .Lvl_abort\n"
    "1: .ascii \"vibe: runtime error: invalid Buffer handle\\n\"\n2:\n"
    ".Lvl_bad_index:\n"
    "lea 1f(%rip),%rsi; mov $(2f-1f),%edx; jmp .Lvl_abort\n"
    "1: .ascii \"vibe: runtime error: Buffer index out of bounds\\n\"\n2:\n"
    ".Lvl_no_memory:\n"
    "lea 1f(%rip),%rsi; mov $(2f-1f),%edx; jmp .Lvl_abort\n"
    "1: .ascii \"vibe: runtime error: Buffer allocation failed\\n\"\n2:\n"
    ".Lvl_abort:\n"
    "mov $2,%edi; mov $" STRINGIFY(VIBE_WRITE) ",%eax; int $0x80\n"
    "mov $70,%edi; mov $" STRINGIFY(VIBE_EXIT) ",%eax; int $0x80; ud2\n"
    "vl_end:\n"
    ".popsection\n"
);

static unsigned lang_runtime_start;

static void lang_emit_runtime(void)
{
    lang_runtime_start = pc;
    emit(vl_start, (unsigned long)vl_end - (unsigned long)vl_start);
}

static int lang_invoke(struct token id)
{
    static const struct {
        const char *name;
        const unsigned char *code;
        unsigned args;
    } intrinsics[] = {
        {"__v_new", vl_new, 1}, {"__v_len", vl_len, 1},
        {"__v_get", vl_get, 2}, {"__v_set", vl_set, 3},
        {"__v_bool", vl_bool, 1}, {"__v_clear", vl_clear, 1},
        {"__v_rect", vl_rect, 5}, {"__v_circle", vl_circle, 4},
        {"__v_text", vl_text, 4}
    };
    for (unsigned i = 0; i < sizeof(intrinsics) / sizeof(*intrinsics); ++i) {
        if (!matches(id, intrinsics[i].name)) continue;
        for (unsigned j = 0; j < intrinsics[i].args; ++j) {
            if (j) expect(',');
            if (intrinsics[i].code == vl_text && j == 2) constant(canvas_text_literal());
            else expression();
            op(0x50);  /* push rax */
        }
        expect(')');
        call(lang_runtime_start + (unsigned long)intrinsics[i].code - (unsigned long)vl_start);
        return 1;
    }
    return 0;
}

#endif
