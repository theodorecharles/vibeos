; Video discovery and E820 memory map in real mode; ATA loads kernel above 1MiB.
[org 0x8000]
[bits 16]
%ifndef KERNEL_SECTORS
%define KERNEL_SECTORS 128
%endif
%ifndef VIDEO_WIDTH
%define VIDEO_WIDTH 1280
%endif
%ifndef VIDEO_HEIGHT
%define VIDEO_HEIGHT 800
%endif
%if VIDEO_WIDTH > 1920 || VIDEO_HEIGHT > 1080 || VIDEO_WIDTH < 320 || VIDEO_HEIGHT < 200
%error "Video size must be between 320x200 and 1920x1080"
%endif
BOOTINFO equ 0x5000
MODEINFO equ 0x5200
VBEINFO equ 0x5400
E820INFO equ 0x6000
start:
    xor ax, ax
    mov ds, ax
    mov es, ax
    cld
    mov [boot_drive], dl
    call memory_map
    call setup_video
    cli
    in al, 0x92
    or al, 2
    and al, 0xfe
    out 0x92, al
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:protected_start
memory_map:
    xor ebx, ebx
    mov di, E820INFO
    mov dword [BOOTINFO + 24], 0
.next:
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    mov dword [es:di + 20], 1
    int 0x15
    jc .done
    cmp eax, 0x534d4150
    jne .done
    inc dword [BOOTINFO + 24]
    add di, 24
    cmp di, E820INFO + 24*64
    jae .done
    test ebx, ebx
    jnz .next
.done:
    ret
setup_video:
    mov dword [VBEINFO], 'VBE2'
    mov ax, 0x4f00
    mov di, VBEINFO
    int 0x10
    cmp ax, 0x004f
    jne .vga
    mov si, preferences
.pref:
    mov ax, [si]
    test ax, ax
    jz .vga
    mov [wanted_w], ax
    mov ax, [si+2]
    mov [wanted_h], ax
    add si, 4
    mov [pref_ptr], si
    mov ax, [VBEINFO + 0x10]
    mov fs, ax
    mov si, [VBEINFO + 0x0e]
    mov word [scan_count], 512
.mode:
    dec word [scan_count]
    jz .next_pref
    mov cx, [fs:si]
    add si, 2
    cmp cx, 0xffff
    je .next_pref
    mov [mode_ptr], si
    mov [mode_num], cx
    push fs
    mov di, MODEINFO
    mov ax, 0x4f01
    int 0x10
    pop fs
    mov si, [mode_ptr]
    cmp ax, 0x004f
    jne .mode
    mov ax, [MODEINFO]
    and ax, 0x91
    cmp ax, 0x91
    jne .mode
    cmp byte [MODEINFO+0x1b], 6
    jne .mode
    cmp byte [MODEINFO+0x19], 32
    jne .mode
    ; Kernel native framebuffer is XRGB8888.
    cmp word [MODEINFO+0x1f], 0x1008
    jne .mode
    cmp word [MODEINFO+0x21], 0x0808
    jne .mode
    cmp word [MODEINFO+0x23], 0x0008
    jne .mode
    mov ax, [wanted_w]
    cmp ax, [MODEINFO+0x12]
    jne .mode
    mov ax, [wanted_h]
    cmp ax, [MODEINFO+0x14]
    jne .mode
    mov bx, [mode_num]
    or bx, 0x4000
    mov ax, 0x4f02
    int 0x10
    cmp ax, 0x004f
    jne .next_pref
    mov dword [BOOTINFO], 0x31454256
    mov eax, [MODEINFO+0x28]
    mov [BOOTINFO+4], eax
    movzx eax, word [MODEINFO+0x10]
    mov [BOOTINFO+8], eax
    movzx eax, word [MODEINFO+0x12]
    mov [BOOTINFO+12], eax
    movzx eax, word [MODEINFO+0x14]
    mov [BOOTINFO+16], eax
    mov dword [BOOTINFO+20], 32
    ret
.next_pref:
    mov si, [pref_ptr]
    jmp .pref
.vga:
    mov ax, 0x13
    int 0x10
    mov dword [BOOTINFO], 0x31414756
    mov dword [BOOTINFO+4], 0xa0000
    mov dword [BOOTINFO+8], 320
    mov dword [BOOTINFO+12], 320
    mov dword [BOOTINFO+16], 200
    mov dword [BOOTINFO+20], 8
    ret
preferences:
    dw VIDEO_WIDTH, VIDEO_HEIGHT, 1280, 720, 1024, 768, 800, 600, 640, 480, 0, 0
wanted_w: dw 0
wanted_h: dw 0
pref_ptr: dw 0
mode_ptr: dw 0
mode_num: dw 0
scan_count: dw 0
boot_drive: db 0
align 8
gdt:
    dq 0
    dq 0x00cf9a000000ffff
    dq 0x00cf92000000ffff
gdtr:
    dw $-gdt-1
    dd gdt
[bits 32]
protected_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x01f00000
    cld
    ; Enable x87 for the original DOOM math code.
    mov eax, cr0
    and eax, 0xfffffff3
    or eax, 2
    mov cr0, eax
    fninit
    mov edi, 0x100000
    mov ebx, 16
    mov ebp, KERNEL_SECTORS
.read:
    mov dx, 0x1f7
    call wait_not_busy
    mov eax, ebx
    shr eax, 24
    and al, 0x0f
    or al, 0xe0
    mov dx, 0x1f6
    out dx, al
    mov dx, 0x3f6
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    mov dx, 0x1f2
    mov al, 1
    out dx, al
    inc dx
    mov eax, ebx
    out dx, al
    inc dx
    shr eax, 8
    out dx, al
    inc dx
    shr eax, 8
    out dx, al
    mov dx, 0x1f7
    mov al, 0x20
    out dx, al
    mov ecx, 10000000
.wait:
    in al, dx
    test al, 0x80
    jnz .again
    test al, 0x21
    jnz fail
    test al, 8
    jnz .ready
.again:
    loop .wait
    jmp fail
.ready:
    mov dx, 0x1f0
    mov ecx, 256
    rep insw
    inc ebx
    dec ebp
    jnz .read
    mov eax, 0x100000
    jmp eax
wait_not_busy:
    mov ecx, 10000000
.loop:
    in al, dx
    test al, 0x80
    jz .done
    loop .loop
    jmp fail
.done:
    ret
fail:
    mov dx, 0x3f8
    mov al, '!'
    out dx, al
    cli
    hlt
    jmp fail
times 4096-($-$$) db 0
