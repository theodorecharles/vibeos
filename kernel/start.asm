[bits 32]
section .text
global _start
extern kmain
extern __bss_start
extern __bss_end
_start:
    cli
    cld
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb
    call kmain
.halt:
    cli
    hlt
    jmp .halt

global irq_timer_stub
extern timer_interrupt
irq_timer_stub:
    cld
    pushad
    call timer_interrupt
    popad
    iretd

global exception_stub
extern kernel_fault
exception_stub:
    cli
    cld
    pushad
    call kernel_fault
    jmp _start.halt
section .note.GNU-stack noalloc noexec nowrite progbits
