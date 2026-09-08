; Stage one: BIOS EDD loads the fixed eight-sector second stage.
[org 0x7c00]
[bits 16]
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    sti
    mov [drive], dl
    mov si, dap
    mov ah, 0x42
    int 0x13
    jc error
    mov dl, [drive]
    jmp 0:0x8000
error:
    mov si, msg
.print:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0e
    mov bx, 7
    int 0x10
    jmp .print
.halt:
    cli
    hlt
    jmp .halt
drive: db 0
msg: db 'VibeOS: stage two disk read failed', 0
align 4
dap: db 0x10, 0
    dw 8
    dw 0x8000, 0
    dq 1
times 510-($-$$) db 0
dw 0xaa55
