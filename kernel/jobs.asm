[bits 32]
; Fixed, position-independent user text. This page has no kernel objects.
section .rodata.job align=4096
align 4096
global job_program, job_program_end, job_wordcount, job_loop, job_bad_instruction, job_bounds
job_program:
job_wordcount:
    xor esi, esi                  ; byte offset into private document copy
    xor edi, edi                  ; words
    xor edx, edx                  ; newlines
    xor ebx, ebx                  ; inside word
.next:
    test ecx, ecx
    jz .done
    mov al, [esi]
    inc esi
    dec ecx
    cmp al, 10
    jne .space
    inc edx
.space:
    cmp al, 32
    ja .word
    xor ebx, ebx
    jmp .next
.word:
    test ebx, ebx
    jnz .next
    inc edi
    inc ebx
    jmp .next
.done:
    mov eax, 1                   ; completion is the only supported system call
    int 0x80
job_bad_instruction:
    ud2
job_loop:
    pause
    jmp job_loop
job_bounds:
    mov eax, [0x12000]           ; read one page past the task's data/stack limit
    mov eax, 2                   ; report a failed protection check if it returned
    int 0x80
job_program_end:
align 4096

section .bss
align 4
job_kernel_sp: resd 1
job_old_cr0: resd 1
job_old_cr3: resd 1

section .text
extern job_directory, job_context, job_capture, job_fault, timer_interrupt, kernel_fault
global job_enter, job_timer_entry, job_complete_entry, job_exception_table
job_enter:
    pushfd
    cli
    pushad
    mov [job_kernel_sp], esp
    mov eax, cr3
    mov [job_old_cr3], eax
    mov eax, cr0
    mov [job_old_cr0], eax
    mov edx, job_directory
    mov cr3, edx
    or eax, 0x80010008           ; paging, supervisor write protection, FPU trap
    mov cr0, eax
    push dword 0x23
    push dword [job_context + 40]
    push dword [job_context + 36]
    push dword 0x1b
    push dword [job_context + 32]
    mov ecx, 8
.copy_registers:
    push dword [job_context + ecx*4 - 4]
    loop .copy_registers
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    popad
    iretd

; All job traps arrive on SS0:ESP0. Incoming user DS/ES have restricted
; bases. Restore trusted selectors and paging before any C or device access.
%macro leave_job_address_space 0
    cld
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov eax, [job_old_cr0]
    mov cr0, eax
    mov eax, [job_old_cr3]
    mov cr3, eax
%endmacro

job_timer_entry:
    cld
    pushad
    test byte [esp + 36], 3
    jnz .user
    call timer_interrupt
    popad
    iretd
.user:
    leave_job_address_space
    call timer_interrupt
    mov eax, esp
    push dword 0
    push eax
    call job_capture
    jmp job_return

job_complete_entry:
    pushad
    test byte [esp + 36], 3
    jz .unexpected
    leave_job_address_space
    mov eax, esp
    push dword 1
    push eax
    call job_capture
    jmp job_return
.unexpected:
    cld
    call kernel_fault

job_return:
    mov esp, [job_kernel_sp]
    popad
    popfd
    ret

; CPU exceptions share a normalized vector/error frame. Only a fault whose
; saved code selector was ring 3 is recoverable as an application failure.
%assign vector 0
%rep 32
job_vector_%+vector:
%if vector != 8 && vector != 10 && vector != 11 && vector != 12 && vector != 13 && vector != 14 && vector != 17 && vector != 21 && vector != 29 && vector != 30
    push dword 0
%endif
    push dword vector
    jmp job_exception
%assign vector vector+1
%endrep
job_exception:
    cld
    pushad
    test byte [esp + 44], 3
    jz .kernel
    leave_job_address_space
    push dword [esp + 40]        ; user instruction offset
    push dword [esp + 40]        ; CPU error code (stack changed)
    push dword [esp + 40]        ; vector
    call job_fault
    jmp job_return
.kernel:
    call kernel_fault

section .rodata
align 4
job_exception_table:
%assign vector 0
%rep 32
    dd job_vector_%+vector
%assign vector vector+1
%endrep
section .note.GNU-stack noalloc noexec nowrite progbits
