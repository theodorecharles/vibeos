#include "../kernel/x64/abi.h"

.text
.globl _start
.type _start,@function
_start:
    cld
    xor %ebp, %ebp
    # The initial stack is 16-byte aligned and holds argc then argv.
    lea __init_begin(%rip), %rbx
    lea __init_end(%rip), %r12
1:
    cmp %r12, %rbx
    jae 2f
    call *(%rbx)
    add $8, %rbx
    jmp 1b
2:
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    call main
    mov %eax, %edi
    mov $VIBE_EXIT, %eax
    int $0x80
    ud2
.size _start, .-_start
.section .note.GNU-stack,"",@progbits
