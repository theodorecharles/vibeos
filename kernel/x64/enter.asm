; Single-CPU VibeOS dispatch between the protected-mode desktop and a
; 64-bit user process. The low kernel and both stacks are identity-mapped.
; The process can only return via a masked interrupt gate. The desktop's
; paging, descriptor tables and 32-bit task state are restored before C.
[bits 32]
%define EFER 0xc0000080
%define PML4 0x08000000
%define KERNEL_CS 0x08
%define KERNEL_DS 0x10
%define LONG_CS 0x18
%define USER_CS 0x23
%define USER_DS 0x2b
%define TSS 0x30

section .bss
align 16
kernel_fp: resb 512
old_sp:    resd 1
old_cr0:   resd 1
old_cr3:   resd 1
old_cr4:   resd 1
old_efer:  resd 2
old_gdtr:  resb 6
old_idtr:  resb 6
old_tr:    resw 1

section .text
global x64_available, x64_enter
extern x64_gdtr, x64_idtr, x64_gdt, x64_ctx, x64_user_fp, x64_offset, timer_interrupt

; Check capabilities before touching the long-mode MSR or page tables.
x64_available:
    push ebx
    mov eax, cr0
    test eax, 1 << 31             ; the thunk expects a flat unpaged kernel
    jnz .unsupported
    str ax
    test ax, ax                   ; job_install must have installed a TSS
    jz .unsupported
    test ax, 7                    ; ring-0 GDT selector
    jnz .unsupported
    mov eax, 1
    cpuid
    mov ebx, edx
    and edx, 0x07000060           ; SSE2, SSE, FXSAVE, PAE, MSR
    cmp edx, 0x07000060
    jne .unsupported
    test ebx, 1 << 11             ; SEP
    jz .no_sysenter
    mov ecx, 0x174                ; VibeOS must leave SYSENTER_CS disabled
    rdmsr
    test ax, ax
    jnz .unsupported
.no_sysenter:
    mov eax, 0x80000000
    cpuid
    cmp eax, 0x80000001
    jb .unsupported
    mov eax, 0x80000001
    cpuid
    and edx, 0x20100000           ; LM, NX
    cmp edx, 0x20100000
    jne .unsupported
    mov eax, 1
    pop ebx
    ret
.unsupported:
    xor eax, eax
    pop ebx
    ret

x64_enter:
    pushfd
    cli
    pushad
    mov [old_sp], esp
    sgdt [old_gdtr]
    sidt [old_idtr]
    str [old_tr]
    mov eax, cr0
    mov [old_cr0], eax
    mov eax, cr3
    mov [old_cr3], eax
    mov eax, cr4
    mov [old_cr4], eax

    ; A fixed feature set also keeps all user SIMD state inside FXSAVE.
    mov eax, 0x620                ; PAE, OSFXSR, OSXMMEXCPT
    mov cr4, eax
    mov eax, [x64_offset]
    add eax, PML4
    mov cr3, eax
    mov ecx, EFER
    rdmsr
    mov [old_efer], eax
    mov [old_efer+4], edx
    and eax, ~1                   ; keep SYSCALL disabled
    or eax, 0x900                 ; LME, NXE
    wrmsr
    and byte [x64_gdt + TSS + 5], 0xfd
    lgdt [x64_gdtr]
    lidt [x64_idtr]
    mov eax, [old_cr0]
    and eax, ~0x0c                ; EM=TS=0
    or eax, 0x80010022            ; paging, write protection, NE, MP
    mov cr0, eax
    jmp LONG_CS:long_entry

[bits 64]
long_entry:
    mov ax, TSS
    ltr ax
    mov eax, kernel_fp
    fxsave64 [rax]
    mov eax, [rel x64_user_fp]
    fxrstor64 [rax]

    ; Install only the user data selector, never a ring-0 data selector.
    mov ax, USER_DS
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov eax, x64_ctx
    push USER_DS
    push qword [rax + 7*8]       ; RSP
    mov ecx, [rax + 17*8]
    and ecx, 0x0cd5              ; arithmetic flags and DF
    or ecx, 0x202                ; IF on, IOPL=0, no NT/VM
    push rcx
    push USER_CS
    push qword [rax + 16*8]      ; RIP
    mov rbx, [rax + 1*8]
    mov rcx, [rax + 2*8]
    mov rdx, [rax + 3*8]
    mov rsi, [rax + 4*8]
    mov rdi, [rax + 5*8]
    mov rbp, [rax + 6*8]
    mov r8,  [rax + 8*8]
    mov r9,  [rax + 9*8]
    mov r10, [rax + 10*8]
    mov r11, [rax + 11*8]
    mov r12, [rax + 12*8]
    mov r13, [rax + 13*8]
    mov r14, [rax + 14*8]
    mov r15, [rax + 15*8]
    mov rax, [rax]
    iretq

; Normalize all exception, PIT and system call frames on IST1.
%assign vector 0
%rep 33
trap_%+vector:
%if vector != 8 && vector != 10 && vector != 11 && vector != 12 && vector != 13 && vector != 14 && vector != 17 && vector != 21 && vector != 29 && vector != 30
    push 0
%endif
    push vector
    jmp trap_common
%assign vector vector+1
%endrep
trap_128:
    push 0
    push 128

trap_common:
    cld
    push rax
    mov eax, x64_ctx
    mov [rax + 1*8], rbx
    mov [rax + 2*8], rcx
    mov [rax + 3*8], rdx
    mov [rax + 4*8], rsi
    mov [rax + 5*8], rdi
    mov [rax + 6*8], rbp
    mov [rax + 8*8], r8
    mov [rax + 9*8], r9
    mov [rax + 10*8], r10
    mov [rax + 11*8], r11
    mov [rax + 12*8], r12
    mov [rax + 13*8], r13
    mov [rax + 14*8], r14
    mov [rax + 15*8], r15
    pop qword [rax]
    pop rdi                      ; vector, retained through mode change
    pop qword [rax + 18*8]       ; CPU error code, zero if none
    pop qword [rax + 16*8]       ; RIP
    pop rcx                      ; CS
    pop qword [rax + 17*8]       ; RFLAGS
    pop qword [rax + 7*8]        ; RSP
    xor edx, edx
    cmp edi, 14
    jne .not_pf
    mov rdx, cr2
.not_pf:
    mov [rax + 19*8], rdx
    mov eax, [rel x64_user_fp]
    fxsave64 [rax]
    mov eax, kernel_fp
    fxrstor64 [rax]

    mov ax, KERNEL_DS
    mov ss, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push KERNEL_CS
    mov eax, compat_entry
    push rax
    retfq

[bits 32]
compat_entry:
    mov eax, [old_cr0]
    mov cr0, eax                 ; PG=0, exits IA-32e
    mov ecx, EFER
    mov eax, [old_efer]
    mov edx, [old_efer+4]
    wrmsr
    mov eax, [old_cr4]
    mov cr4, eax
    mov eax, [old_cr3]
    mov cr3, eax
    lgdt [old_gdtr]
    lidt [old_idtr]
    movzx eax, word [old_tr]
    mov edx, [old_gdtr+2]
    and byte [edx+eax+5], 0xfd   ; clear busy before reloading 32-bit TSS
    ltr ax
    mov esp, [old_sp]
    mov [esp+28], edi            ; saved EAX = trap vector
    cmp edi, 32
    jne .return
    and esp, -16
    call timer_interrupt         ; PIT tick, audio and master PIC EOI
    mov esp, [old_sp]
.return:
    popad
    popfd
    ret

section .rodata
align 4
global x64_vectors
x64_vectors:
%assign vector 0
%rep 33
    dd trap_%+vector
%assign vector vector+1
%endrep
    dd trap_128
section .note.GNU-stack noalloc noexec nowrite progbits
