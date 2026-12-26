; VibeBoot 2.0: Graphical Boot Manager, Snapshot Rollback & Dual-Extent Loader.
; Real mode discovers E820 RAM, BIOS 8x8 ROM font, and VBE 32-bit XRGB8888;
; protected mode renders VibeBoot 2.0, verifies SNAP_META_LBA (CRC-32), handles
; interactive/auto rollback and boot flags, and loads the kernel above 1 MiB.
[org 0x8000]
[bits 16]

%ifndef KERNEL_SECTORS
%define KERNEL_SECTORS 128
%endif
%define KERNEL_LBA        16
%define HEAD_SECTORS      (2048 - KERNEL_LBA)
%define TAIL_LBA          4096
%define TAIL_END          8191
%define MAX_SECTORS       (HEAD_SECTORS + TAIL_END - TAIL_LBA)
%if KERNEL_SECTORS < 1 || KERNEL_SECTORS > MAX_SECTORS
%error "Kernel does not fit in the boot extents"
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

; Low-memory handoff & scratch regions (strictly below boot sector at 0x7c00).
BOOTINFO equ 0x5000     ; +28: slot (0..3), +32: flags, +36: loaded sectors
MODEINFO equ 0x5200
VBEINFO  equ 0x5400
SNAPBUF  equ 0x5800     ; 512-byte SNAP_META_LBA buffer (zeroed if invalid)
STATE    equ 0x5a00     ; Runtime state in RAM (0 bytes inside stage2.bin)
E820INFO equ 0x6000

; Offsets within STATE (0x5a00..0x5aff).
ST_FONT   equ 0x00
ST_RAM    equ 0x04
ST_CX     equ 0x08
ST_CY     equ 0x0c
ST_X      equ 0x10
ST_Y      equ 0x14
ST_COL    equ 0x18
ST_SLOT   equ 0x1c
ST_FLAGS  equ 0x20
ST_TICKS  equ 0x24
ST_LTOT   equ 0x28
ST_LDONE  equ 0x2c
ST_SLOTOK equ 0x30
ST_VBE    equ 0x34
ST_SER    equ 0x35
ST_SNAPC  equ 0x36
ST_MENU   equ 0x37
ST_INFO   equ 0x38
ST_DIRTY  equ 0x39
ST_PAUSED equ 0x3a
ST_SCALE  equ 0x3b
ST_EARLYK equ 0x3c
ST_NUM    equ 0x40
; Real-mode VBE scratch (reuses STATE+0x50, 0 bytes in binary).
RM_WW     equ STATE + 0x50
RM_WH     equ STATE + 0x52
RM_PP     equ STATE + 0x54
RM_MP     equ STATE + 0x56
RM_MN     equ STATE + 0x58
RM_SC     equ STATE + 0x5a

; Snapshot disk layout (must match kernel/snapshot.inc).
SNAP_META_LBA   equ 147456
SNAP_SLOT0_LBA  equ 147460
SNAP_SLOT2_END  equ 166028
SNAP_SLOTS_OFF  equ 80
SNAP_SLOT_SIZE  equ 112

CARD_W equ 600
CARD_H equ 420

; 15-color palette (index 0 = no border, pal starts at index 1).
P_NONE   equ 0
P_CARD   equ 1
P_BORDER equ 2
P_PANEL  equ 3
P_ROWDIM equ 4
P_SELBG  equ 5
P_CYAN   equ 6
P_CYAN2  equ 7
P_SKY    equ 8
P_WHITE  equ 9
P_TEXT   equ 10
P_MUTED  equ 11
P_GREEN  equ 12
P_AMBER  equ 13
P_GLOW   equ 14
P_CYANHI equ 15

%define XY(x,y)       (((y) << 16) | ((x) & 0xffff))
%define WH(w,h)       (((h) << 16) | ((w) & 0xffff))
%define XYC(x,y,c)    (((c) << 24) | ((y) << 8) | ((x) & 0xff))
%define BOXC(fill,bd) (((bd) << 8) | (fill))

FLAG_VERBOSE       equ 1
FLAG_SAFE          equ 2
FLAG_HICONTRAST    equ 4
FLAG_AUTO_ROLLBACK equ 8

ACT_NONE   equ 0
ACT_BOOT   equ 1
ACT_ESC    equ 2
ACT_UP     equ 3
ACT_DOWN   equ 4
ACT_0      equ 5
ACT_1      equ 6
ACT_2      equ 7
ACT_3      equ 8
ACT_V      equ 9
ACT_S      equ 10
ACT_H      equ 11
ACT_I      equ 12
ACT_REBOOT equ 13
ACT_PAUSE  equ 14

start:
    xor ax, ax
    mov ds, ax
    mov es, ax
    cld
    mov di, STATE
    mov cx, 64
    rep stosw
    call memory_map
    ; Query BIOS 8x8 ROM bitmap font (ES:BP -> linear address).
    push es
    mov ax, 0x1130
    mov bh, 0x03
    int 0x10
    xor eax, eax
    mov ax, es
    shl eax, 4
    movzx ebx, bp
    add eax, ebx
    pop es
    test eax, eax
    jnz .font_ok
    mov eax, 0x000ffa6e
.font_ok:
    mov [STATE + ST_FONT], eax
    call setup_video
    mov ah, 0x01
    int 0x16
    jz .no_key
    xor ah, ah
    int 0x16
    mov byte [STATE + ST_EARLYK], 1
.no_key:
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
    mov [RM_WW], ax
    mov ax, [si+2]
    mov [RM_WH], ax
    add si, 4
    mov [RM_PP], si
    mov ax, [VBEINFO + 0x10]
    mov fs, ax
    mov si, [VBEINFO + 0x0e]
    mov word [RM_SC], 512
.mode:
    dec word [RM_SC]
    jz .next_pref
    mov cx, [fs:si]
    add si, 2
    cmp cx, 0xffff
    je .next_pref
    mov [RM_MP], si
    mov [RM_MN], cx
    push fs
    mov di, MODEINFO
    mov ax, 0x4f01
    int 0x10
    pop fs
    mov si, [RM_MP]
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
    cmp word [MODEINFO+0x1f], 0x1008
    jne .mode
    cmp word [MODEINFO+0x21], 0x0808
    jne .mode
    cmp word [MODEINFO+0x23], 0x0008
    jne .mode
    mov ax, [RM_WW]
    cmp ax, [MODEINFO+0x12]
    jne .mode
    mov ax, [RM_WH]
    cmp ax, [MODEINFO+0x14]
    jne .mode
    mov bx, [RM_MN]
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
    mov si, [RM_PP]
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
    mov eax, cr0
    and eax, 0xfffffff3
    or eax, 2
    mov cr0, eax
    fninit

    mov ebp, STATE
    mov byte [ebp + ST_SLOTOK], 1
    mov byte [ebp + ST_SCALE], 1

    ; Detect COM1 (16550 scratch register probe) and configure 38400 8N1.
    mov dx, 0x3ff
    mov al, 0x5a
    out dx, al
    in al, dx
    cmp al, 0x5a
    jne .ser_done
    mov byte [ebp + ST_SER], 1
    mov esi, ser_init_tbl
    mov cl, 7
.ser_i:
    mov dl, [esi]
    mov al, [esi + 1]
    out dx, al
    add esi, 2
    dec cl
    jnz .ser_i
.ser_done:

    ; Compute E820 total usable RAM in MiB.
    xor edi, edi
    mov ecx, [BOOTINFO + 24]
    cmp ecx, 64
    jbe .e8_ok
    mov ecx, 64
.e8_ok:
    mov esi, E820INFO
    jecxz .e8_done
.e8_lp:
    cmp dword [esi + 16], 1
    jne .e8_sk
    mov eax, [esi + 8]
    mov edx, [esi + 12]
    shrd eax, edx, 10
    add edi, eax
.e8_sk:
    add esi, 24
    loop .e8_lp
.e8_done:
    shr edi, 10
    mov [ebp + ST_RAM], edi

    ; Compute centered card coordinates if VBE 32-bit mode >= 600x420.
    cmp dword [BOOTINFO], 0x31454256
    jne .vbe_done
    cmp byte [BOOTINFO + 20], 32
    jne .vbe_done
    mov eax, [BOOTINFO + 12]
    sub eax, CARD_W
    jb .vbe_done
    mov edx, [BOOTINFO + 16]
    sub edx, CARD_H
    jb .vbe_done
    mov byte [ebp + ST_VBE], 1
    shr eax, 1
    mov [ebp + ST_CX], eax
    shr edx, 1
    mov [ebp + ST_CY], edx
.vbe_done:

    call load_snap_meta

    ; Trigger interactive menu on early BIOS key, pending PS/2 byte, or COM1 RX byte.
    cmp byte [ebp + ST_EARLYK], 0
    jne .want_menu
    in al, 0x64
    cmp al, 0xff
    je .chk_ser
    and al, 0x21
    cmp al, 0x01
    je .want_menu
.chk_ser:
    cmp byte [ebp + ST_SER], 0
    je .chk_pol
    mov dx, 0x3fd
    in al, dx
    test al, 1
    jz .chk_pol
.want_menu:
    mov byte [ebp + ST_MENU], 1

.chk_pol:
    ; SNAPBUF is zeroed whenever SNAP_META_LBA is missing or corrupt.
    mov esi, SNAPBUF
    mov eax, [esi + 44]
    and eax, 7
    mov [ebp + ST_FLAGS], eax
    ; 1) Explicit one-shot slot (1..3).
    mov eax, [esi + 24]
    call is_snap_ok
    jnc .chk_pend
    mov [ebp + ST_SLOT], eax
    mov dword [esi + 24], 0
    mov byte [ebp + ST_DIRTY], 1
    jmp .ui_start
.chk_pend:
    ; 2) Auto-rollback if pending_update==1 and boot_attempts>=2.
    cmp dword [esi + 28], 1
    jne .chk_mflg
    cmp dword [esi + 32], 2
    jb .chk_mflg
    mov eax, [esi + 36]
    call is_snap_ok
    jnc .chk_mflg
    mov [ebp + ST_SLOT], eax
    or dword [ebp + ST_FLAGS], FLAG_AUTO_ROLLBACK
    jmp .ui_start
.chk_mflg:
    cmp dword [esi + 20], 0
    je .ui_start
    mov byte [ebp + ST_MENU], 1

.ui_start:
    call ui_render_full
    cmp byte [ebp + ST_MENU], 0
    je .do_boot
    call ser_print_menu
    call menu_loop

.do_boot:
    mov esi, SNAPBUF
    cmp byte [ebp + ST_SLOT], 0
    jne .flush
    cmp dword [esi + 28], 1
    jne .flush
    cmp dword [esi + 32], 2
    jae .flush
    inc dword [esi + 32]
    mov byte [ebp + ST_DIRTY], 1
.flush:
    cmp byte [ebp + ST_DIRTY], 0
    je .resolve
    mov ecx, 508
    call calc_crc32
    mov [esi + 508], eax
    mov ebx, SNAP_META_LBA
    call ata_write_one

.resolve:
    mov eax, [ebp + ST_SLOT]
    mov [BOOTINFO + 28], eax
    mov edx, [ebp + ST_FLAGS]
    mov [BOOTINFO + 32], edx
    push edx
    push eax
    mov esi, s_sb
    call fmt_ser
    mov esi, s_ld
    call ui_status
    add esp, 8

    test eax, eax
    jnz .load_snap

    ; Active kernel: honor SNAP_META.active_kernel_sectors iff LBA 16 CRC matches.
    mov ecx, KERNEL_SECTORS
    mov eax, [SNAPBUF + 12]
    dec eax
    cmp eax, MAX_SECTORS
    jae .act_go
    push ebp
    mov edi, 0x100000
    mov ebx, KERNEL_LBA
    mov ebp, 1
    call read_extent
    pop ebp
    jc .act_go
    mov esi, 0x100000
    push ecx
    mov ecx, 512
    call calc_crc32
    pop ecx
    cmp eax, [SNAPBUF + 72]
    jne .act_go
    mov ecx, [SNAPBUF + 12]
.act_go:
    mov ebx, KERNEL_LBA
    jmp .load_common

.load_snap:
    dec eax
    imul eax, SNAP_SLOT_SIZE
    add eax, SNAPBUF + SNAP_SLOTS_OFF
    mov ebx, [eax + 4]
    mov ecx, [eax + 8]

.load_common:
    mov [BOOTINFO + 36], ecx
    mov [ebp + ST_LTOT], ecx
    mov edi, 0x100000
    cmp byte [ebp + ST_SLOT], 0
    jne .load_one
    cmp ecx, HEAD_SECTORS
    jbe .load_one
    push ecx
    mov ebp, HEAD_SECTORS
    call read_extent
    jc fail
    pop ecx
    sub ecx, HEAD_SECTORS
    mov ebx, TAIL_LBA
.load_one:
    mov ebp, ecx
    call read_extent
    jc fail
    mov eax, [STATE + ST_LTOT]
    mov ebx, eax
    call gui_progress
    mov eax, 0x100000
    jmp eax

is_snap_ok:
    cmp eax, 1
    jb .no
    cmp eax, 3
    ja .no
    cmp byte [ebp + ST_SLOTOK + eax], 1
    jne .no
    stc
    ret
.no:
    clc
    ret

; ---------------- Interactive Menu & Input ----------------
menu_loop:
    mov word [ebp + ST_TICKS], 300
.loop:
    call ui_countdown
    in al, 0x61
    and al, 0xfc
    or al, 1
    out 0x61, al
    mov al, 0xb0
    out 0x43, al
    mov al, 0x9c
    out 0x42, al
    mov al, 0x2e
    out 0x42, al
    mov ecx, 400000
.poll:
    push ecx
    call poll_input
    pop ecx
    test al, al
    jnz .key
    in al, 0x61
    test al, 0x20
    jnz .tick
    loop .poll
.tick:
    cmp byte [ebp + ST_PAUSED], 0
    jne .loop
    dec dword [ebp + ST_TICKS]
    jnz .loop
    ret
.key:
    cmp al, ACT_BOOT
    je .done
    call apply_action
    cmp al, ACT_BOOT
    je .done
    call ui_render_body
    jmp .loop
.done:
    ret

lookup_key:
.lp:
    cmp byte [esi], 0
    je .miss
    cmp al, [esi]
    je .hit
    add esi, 2
    jmp .lp
.hit:
    mov al, [esi + 1]
    ret
.miss:
    xor al, al
    ret

poll_input:
    in al, 0x64
    cmp al, 0xff
    je .try_ser
    test al, 1
    jz .try_ser
    test al, 0x20
    jz .ps2
    in al, 0x60
    jmp .try_ser
.ps2:
    in al, 0x60
    cmp al, 0xe0
    je .none
    test al, 0x80
    jnz .try_ser
    mov esi, tbl_ps2
    call lookup_key
    test al, al
    jnz .ret
.try_ser:
    cmp byte [ebp + ST_SER], 0
    je .none
    mov dx, 0x3fd
    in al, dx
    test al, 1
    jz .none
    mov dl, 0xf8
    in al, dx
    cmp al, 'a'
    jb .st
    cmp al, 'z'
    ja .st
    sub al, 32
.st:
    mov esi, tbl_ser
    jmp lookup_key
.none:
    xor al, al
.ret:
    ret

apply_action:
    cmp al, ACT_ESC
    jne .ud
    cmp byte [ebp + ST_INFO], 0
    je .boot
    mov byte [ebp + ST_INFO], 0
    jmp .pause
.ud:
    movzx edx, al
    sub edx, ACT_UP
    cmp edx, 1
    ja .dig
    lea ebx, [edx*2 - 1]
    mov eax, [ebp + ST_SLOT]
.slp:
    add eax, ebx
    and eax, 3
    cmp byte [ebp + ST_SLOTOK + eax], 1
    jne .slp
    mov [ebp + ST_SLOT], eax
    jmp .pause
.dig:
    sub edx, ACT_0 - ACT_UP
    cmp edx, 3
    ja .flg
    cmp byte [ebp + ST_SLOTOK + edx], 1
    jne .nop
    mov [ebp + ST_SLOT], edx
.boot:
    mov al, ACT_BOOT
    ret
.flg:
    sub edx, ACT_V - ACT_0
    cmp edx, 2
    ja .info
    mov cl, dl
    mov eax, 1
    shl eax, cl
    xor [ebp + ST_FLAGS], eax
    jmp .pause
.info:
    cmp dl, ACT_I - ACT_V
    jne .rb
    xor byte [ebp + ST_INFO], 1
    jmp .pause
.rb:
    cmp dl, ACT_REBOOT - ACT_V
    jne .pause
    mov al, 0xfe
    out 0x64, al
    mov dx, 0xcf9
    mov al, 6
    out dx, al
    cli
    hlt
.pause:
    mov byte [ebp + ST_PAUSED], 1
.nop:
    xor al, al
    ret

; ---------------- Metadata & CRC-32 ----------------
calc_crc32:
    push ebx
    push ecx
    push esi
    mov eax, 0xffffffff
.byte:
    xor al, [esi]
    inc esi
    mov bl, 8
.bit:
    shr eax, 1
    jnc .nx
    xor eax, 0xedb88320
.nx:
    dec bl
    jnz .bit
    loop .byte
    not eax
    pop esi
    pop ecx
    pop ebx
    ret

load_snap_meta:
    pushad
    mov edi, SNAPBUF
    mov ebx, SNAP_META_LBA
    mov ebp, 1
    call read_extent
    jc .clear
    mov esi, SNAPBUF
    lodsd
    cmp eax, 'VBSN'
    jne .clear
    lodsd
    cmp eax, 'AP01'
    jne .clear
    lodsd
    dec eax
    jnz .clear
    mov esi, SNAPBUF
    mov ecx, 508
    call calc_crc32
    cmp eax, [esi + 508]
    jne .clear
    mov edi, STATE
    xor ecx, ecx
    add esi, SNAP_SLOTS_OFF
.sl:
    cmp dword [esi], 1
    jne .nx
    mov eax, [esi + 4]
    sub eax, SNAP_SLOT0_LBA
    cmp eax, SNAP_SLOT2_END - SNAP_SLOT0_LBA
    ja .nx
    mov eax, [esi + 8]
    dec eax
    cmp eax, MAX_SECTORS
    jae .nx
    mov byte [edi + ST_SLOTOK + 1 + ecx], 1
    inc byte [edi + ST_SNAPC]
.nx:
    add esi, SNAP_SLOT_SIZE
    inc ecx
    cmp cl, 3
    jb .sl
    popad
    ret
.clear:
    mov edi, SNAPBUF
    xor eax, eax
    mov ecx, 128
    rep stosd
    popad
    ret

; ---------------- VibeBoot 2.0 Graphical UI ----------------
ui_render_full:
    cmp byte [ebp + ST_VBE], 0
    je .ret
    pushad
    ; 1) Obsidian-to-midnight vertical gradient backdrop.
    mov edi, [BOOTINFO + 4]
    mov eax, 0x00070b14
    xor ebx, ebx
.bg:
    push edi
    mov ecx, [BOOTINFO + 12]
    rep stosd
    pop edi
    add edi, [BOOTINFO + 8]
    inc ebx
    test bl, 31
    jnz .bg_nx
    add eax, 0x00000102
.bg_nx:
    cmp ebx, [BOOTINFO + 16]
    jb .bg

    ; 2) Static card chrome table.
    mov esi, ui_chrome
.chr:
    mov eax, [esi]
    cmp eax, -1
    je .chr_done
    mov ebx, [esi + 4]
    mov cx, [esi + 8]
    call box
    add esi, 10
    jmp .chr
.chr_done:

    ; 3) Glowing cyan 5-bar VibeOS waveform logo.
    mov edi, 26
    xor esi, esi
.bar:
    movzx edx, byte [logo_h + esi]
    mov eax, 36
    sub eax, edx
    shl eax, 16
    lea eax, [eax + edi - 1]
    lea ebx, [edx*2 + 2]
    shl ebx, 16
    or ebx, 7
    mov cx, BOXC(P_CYAN, P_GLOW)
    cmp esi, 2
    jne .bd
    mov cx, BOXC(P_CYANHI, P_GLOW)
.bd:
    call box
    add edi, 9
    inc esi
    cmp esi, 5
    jb .bar

    ; 4) Bold 2x title, subtitle, hardware strip, key hints.
    mov byte [ebp + ST_SCALE], 2
    mov eax, XYC(82, 18, P_WHITE)
    mov esi, s_title
    call xy_fmt
    mov byte [ebp + ST_SCALE], 1
    mov eax, XYC(82, 42, P_MUTED)
    mov esi, s_sub
    call xy_fmt

    movzx ecx, byte [ebp + ST_SNAPC]
    push ecx
    push dword KERNEL_SECTORS
    push dword [BOOTINFO + 16]
    push dword [BOOTINFO + 12]
    push dword [ebp + ST_RAM]
    mov eax, XYC(28, 80, P_TEXT)
    mov esi, s_hw
    call xy_fmt
    add esp, 20

    mov eax, XYC(20, 336, P_MUTED)
    mov esi, s_hnt
    call xy_fmt

    call ui_render_body
    popad
.ret:
    ret

ui_render_body:
    cmp byte [ebp + ST_VBE], 0
    je .ret
    pushad
    mov eax, XY(20, 104)
    mov ebx, WH(560, 224)
    mov cx, BOXC(P_CARD, P_NONE)
    call box

    cmp byte [ebp + ST_INFO], 0
    jne .info_view

    mov eax, XYC(22, 108, P_SKY)
    mov esi, s_tgt
    test dword [ebp + ST_FLAGS], FLAG_AUTO_ROLLBACK
    jz .hgo
    mov eax, XYC(22, 108, P_AMBER)
    mov esi, s_arb
.hgo:
    call xy_fmt

    ; 4 target rows (0..3).
    xor esi, esi
.row:
    mov edx, esi
    imul edx, 38
    add edx, 124
    mov eax, edx
    shl eax, 16
    or eax, 20
    mov ebx, WH(560, 32)
    mov cx, BOXC(P_ROWDIM, P_BORDER)
    mov edi, P_MUTED
    cmp byte [ebp + ST_SLOTOK + esi], 1
    jne .rbox
    mov cx, BOXC(P_PANEL, P_BORDER)
    mov edi, P_TEXT
    cmp esi, [ebp + ST_SLOT]
    jne .rbox
    mov cx, BOXC(P_SELBG, P_SKY)
    mov edi, P_WHITE
.rbox:
    call box
    cmp esi, [ebp + ST_SLOT]
    jne .rtxt
    mov ebx, WH(4, 32)
    mov cx, BOXC(P_CYAN, P_NONE)
    call box
.rtxt:
    mov eax, edi
    shl eax, 24
    lea ecx, [edx + 12]
    shl ecx, 8
    or eax, ecx
    or eax, 32
    push esi
    test esi, esi
    jnz .rsnap
    mov ecx, s_act
    cmp byte [SNAPBUF + 48], 0
    je .r0go
    mov ecx, SNAPBUF + 48
.r0go:
    push ecx
    push esi
    mov esi, s_sr
    call xy_fmt
    add esp, 8
    cmp dword [SNAPBUF + 28], 1
    jne .rnx
    mov dword [ebp + ST_COL], 0x00f59e0b
    mov esi, s_pnd
    call fmt_gui
    jmp .rnx
.rsnap:
    cmp byte [ebp + ST_SLOTOK + esi], 1
    je .rsok
    push dword s_emp
    push esi
    mov esi, s_sr
    call xy_fmt
    add esp, 8
    jmp .rnx
.rsok:
    lea edi, [esi - 1]
    imul edi, SNAP_SLOT_SIZE
    add edi, SNAPBUF + SNAP_SLOTS_OFF
    push dword [edi + 8]
    lea ecx, [edi + 72]
    push ecx
    lea ecx, [edi + 40]
    push ecx
    push esi
    mov esi, s_rs
    call xy_fmt
    add esp, 16
.rnx:
    pop esi
    inc esi
    cmp esi, 4
    jb .row

    ; Boot flags bar.
    mov eax, XY(20, 286)
    mov ebx, WH(560, 34)
    mov cx, BOXC(P_PANEL, P_BORDER)
    call box
    mov eax, [ebp + ST_FLAGS]
    mov ecx, 4
.fp:
    mov edx, s_off
    test eax, ecx
    jz .fp0
    mov edx, s_on
.fp0:
    push edx
    shr ecx, 1
    jnz .fp
    mov eax, XYC(32, 299, P_CYAN)
    mov esi, s_flgs
    call xy_fmt
    add esp, 12
    popad
    ret

.info_view:
    mov eax, XYC(22, 108, P_SKY)
    mov esi, s_inf
    call xy_fmt

    push dword [SNAPBUF + 36]
    push dword [SNAPBUF + 32]
    push dword [SNAPBUF + 28]
    push dword [BOOTINFO + 4]
    push dword [BOOTINFO + 24]
    mov eax, XYC(24, 138, P_TEXT)
    mov esi, s_i1
    call xy_fmt
    add esp, 20

    xor ebx, ebx
.isl:
    mov eax, ebx
    imul eax, 28
    add eax, 180
    shl eax, 8
    or eax, 24
    mov edx, (P_MUTED << 24)
    cmp byte [ebp + ST_SLOTOK + 1 + ebx], 1
    jne .iscol
    mov edx, (P_TEXT << 24)
.iscol:
    or eax, edx
    mov edi, ebx
    imul edi, SNAP_SLOT_SIZE
    add edi, SNAPBUF + SNAP_SLOTS_OFF
    push dword [edi + 16]
    push dword [edi + 8]
    push dword [edi + 4]
    lea ecx, [ebx + 1]
    push ecx
    mov esi, s_i3
    call xy_fmt
    add esp, 16
    inc ebx
    cmp bl, 3
    jb .isl
    popad
.ret:
    ret

ui_status:
    pushad
    mov eax, XY(20, 354)
    mov ebx, WH(560, 14)
    mov cx, BOXC(P_CARD, P_NONE)
    call box
    mov eax, XYC(22, 356, P_CYAN)
    call gui_xyc
    popad
    jmp fmt_gui

ui_countdown:
    cmp byte [ebp + ST_VBE], 0
    je .ret
    mov eax, [ebp + ST_TICKS]
    cmp byte [ebp + ST_PAUSED], 0
    je .cnt
    mov esi, s_psd
    call ui_status
    mov eax, 300
    jmp .bar
.cnt:
    push eax
    add eax, 99
    xor edx, edx
    mov ecx, 100
    div ecx
    push eax
    push dword [ebp + ST_SLOT]
    mov esi, s_aut
    call ui_status
    add esp, 8
    pop eax
.bar:
    mov ebx, 300
    jmp gui_progress
.ret:
    ret

gui_progress:
    test ebx, ebx
    jz .ret
    pushad
    cmp eax, ebx
    jbe .cap
    mov eax, ebx
.cap:
    mov ecx, 556
    mul ecx
    div ebx
    push eax
    mov eax, XY(22, 376)
    mov ebx, WH(556, 12)
    mov cx, BOXC(P_ROWDIM, P_NONE)
    call box
    pop edx
    test edx, edx
    jz .done
    mov ebx, (12 << 16)
    or ebx, edx
    mov cx, BOXC(P_CYAN, P_NONE)
    call box
.done:
    popad
.ret:
    ret

; ---------------- Low-Level VBE 32-bit Primitives ----------------
box:
    cmp byte [STATE + ST_VBE], 0
    je .ret
    pushad
    movzx edx, ch
    movsx esi, ax
    sar eax, 16
    movzx ecx, bx
    shr ebx, 16
    test edx, edx
    jz .fill
    mov edi, [pal - 4 + edx*4]
    call fill_raw
    inc esi
    inc eax
    sub ecx, 2
    sub ebx, 2
.fill:
    movzx edx, byte [esp + 24]
    mov edi, [pal - 4 + edx*4]
    call fill_raw
    popad
.ret:
    ret

fill_raw:
    test ecx, ecx
    jle .ret
    test ebx, ebx
    jle .ret
    pushad
    mov edx, STATE
    add esi, [edx + ST_CX]
    add eax, [edx + ST_CY]
    mov ebp, [BOOTINFO + 8]
    imul eax, ebp
    add eax, [BOOTINFO + 4]
    lea edx, [eax + esi*4]
    mov eax, edi
.row:
    mov edi, edx
    push ecx
    rep stosd
    pop ecx
    add edx, ebp
    dec ebx
    jnz .row
    popad
.ret:
    ret

gui_xyc:
    push eax
    mov ecx, STATE
    movzx edx, al
    add edx, [ecx + ST_CX]
    mov [ecx + ST_X], edx
    shr eax, 8
    movzx edx, ax
    add edx, [ecx + ST_CY]
    mov [ecx + ST_Y], edx
    shr eax, 16
    mov edx, [pal - 4 + eax*4]
    mov [ecx + ST_COL], edx
    pop eax
    ret

xy_fmt:
    call gui_xyc
    jmp fmt_gui

gui_putc:
    cmp byte [STATE + ST_VBE], 0
    je .ret
    cmp al, 32
    jb .ret
    cmp al, 127
    ja .ret
    pushad
    mov edx, STATE
    movzx eax, al
    mov esi, [edx + ST_FONT]
    lea esi, [esi + eax*8]
    mov ebp, [BOOTINFO + 8]
    mov edi, [edx + ST_Y]
    imul edi, ebp
    add edi, [BOOTINFO + 4]
    mov eax, [edx + ST_X]
    lea edi, [edi + eax*4]
    movzx ecx, byte [edx + ST_SCALE]
    mov edx, [edx + ST_COL]
    mov bl, 8
.row:
    mov ah, [esi]
    inc esi
    push edi
    mov bh, 8
.col:
    shl ah, 1
    jnc .sk
    mov [edi], edx
    cmp cl, 2
    jne .sk
    mov [edi + 4], edx
    mov [edi + ebp], edx
    mov [edi + ebp + 4], edx
.sk:
    lea edi, [edi + ecx*4]
    dec bh
    jnz .col
    pop edi
    add edi, ebp
    cmp cl, 2
    jne .rn
    add edi, ebp
.rn:
    dec bl
    jnz .row
    shl ecx, 3
    add [STATE + ST_X], ecx
    popad
.ret:
    ret

fmt_gui:
    push edx
    mov edx, gui_putc
    jmp fmt_core
fmt_ser:
    push edx
    mov edx, ser_putc
fmt_core:
    pushad
    lea ebp, [esp + 40]
.lp:
    lodsb
    test al, al
    jz .done
    cmp al, '%'
    jne .em
    lodsb
    test al, al
    jz .done
    cmp al, 's'
    je .ds
    mov ebx, 10
    cmp al, 'u'
    je .dnum
    mov bl, 16
    cmp al, 'x'
    je .dnum
.em:
    call edx
    jmp .lp
.dnum:
    mov eax, [ebp]
    add ebp, 4
    lea edi, [STATE + ST_NUM + 12]
    mov byte [edi], 0
.div:
    push edx
    xor edx, edx
    div ebx
    add dl, '0'
    cmp dl, '9'
    jbe .dig
    add dl, 7
.dig:
    dec edi
    mov [edi], dl
    pop edx
    test eax, eax
    jnz .div
    jmp .pstr
.ds:
    mov edi, [ebp]
    add ebp, 4
.pstr:
    mov ecx, 28
.slp:
    mov al, [edi]
    test al, al
    jz .lp
    inc edi
    call edx
    loop .slp
    jmp .lp
.done:
    popad
    pop edx
    ret

; ---------------- Serial COM1 (0x3f8) Helpers ----------------
ser_putc:
    cmp byte [STATE + ST_SER], 0
    je .ret
    pushad
    mov ah, al
    mov dx, 0x3fd
    mov ecx, 100000
.wt:
    in al, dx
    test al, 0x20
    jnz .tx
    loop .wt
    jmp .done
.tx:
    mov dl, 0xf8
    mov al, ah
    out dx, al
.done:
    popad
.ret:
    ret

ser_print_menu:
    push dword s_title
    mov esi, s_sh
    call fmt_ser
    add esp, 4
    xor ecx, ecx
.lp:
    cmp byte [ebp + ST_SLOTOK + ecx], 1
    jne .nx
    mov eax, s_act
    test ecx, ecx
    jz .pr
    lea eax, [ecx - 1]
    imul eax, SNAP_SLOT_SIZE
    add eax, SNAPBUF + SNAP_SLOTS_OFF + 40
.pr:
    push eax
    push ecx
    mov esi, s_sr
    call fmt_ser
    add esp, 8
.nx:
    inc ecx
    cmp cl, 4
    jb .lp
    ret

; ---------------- ATA PIO LBA28 Read / Write ----------------
ata_cmd:
    mov dx, 0x1f7
    call wait_not_busy
    jc .ret
    mov eax, ebx
    shr eax, 24
    and al, 0x0f
    or al, 0xe0
    mov dl, 0xf6
    out dx, al
    mov dx, 0x3f6
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    mov dx, 0x1f2
    mov al, cl
    out dx, al
    inc dx
    mov eax, ebx
    out dx, al
    inc dx
    mov al, ah
    out dx, al
    inc dx
    shr eax, 16
    out dx, al
    mov dl, 0xf7
    mov al, ch
    out dx, al
    clc
.ret:
    ret

ata_wait_drq:
    mov dx, 0x1f7
    mov ecx, 10000000
.wt:
    in al, dx
    test al, 0x80
    jnz .ag
    test al, 0x21
    jnz .err
    test al, 8
    jnz .ok
.ag:
    loop .wt
.err:
    stc
    ret
.ok:
    clc
    ret

read_extent:
.read:
    mov esi, ebp
    cmp esi, 128
    jbe .bat
    mov esi, 128
.bat:
    push esi
    mov eax, esi
    mov cl, al
    mov ch, 0x20
    call ata_cmd
    jc .err_pop
.sec:
    call ata_wait_drq
    jc .err_pop
    mov dx, 0x1f0
    mov ecx, 256
    rep insw
    inc ebx
    dec ebp
    dec esi
    jnz .sec
    pop eax
    push ebx
    mov ebx, [STATE + ST_LTOT]
    test ebx, ebx
    jz .np
    add [STATE + ST_LDONE], eax
    mov eax, [STATE + ST_LDONE]
    call gui_progress
.np:
    pop ebx
    test ebp, ebp
    jnz .read
    clc
    ret
.err_pop:
    pop eax
    stc
    ret

ata_write_one:
    pushad
    mov cx, 0x3001
    call ata_cmd
    jc .done
    call ata_wait_drq
    jc .done
    mov dx, 0x1f0
    mov ecx, 256
    rep outsw
    mov dx, 0x3f6
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    mov dx, 0x1f7
    call wait_not_busy
    jc .done
    mov al, 0xe7
    out dx, al
    call wait_not_busy
.done:
    popad
    ret

wait_not_busy:
    push ecx
    mov ecx, 10000000
.lp:
    in al, dx
    test al, 0x80
    jz .ok
    loop .lp
    pop ecx
    stc
    ret
.ok:
    pop ecx
    clc
    ret

fail:
    mov dx, 0x3f8
    mov al, '!'
    out dx, al
    cli
    hlt
    jmp fail

; ---------------- Palette, Tables & Strings ----------------
pal:
    dd 0x000d1526, 0x001e3a5f, 0x00111e33
    dd 0x0009101d, 0x000e3a53, 0x0022d3ee, 0x0006b6d4
    dd 0x0038bdf8, 0x00f8fafc, 0x00cbd5e1, 0x0064748b
    dd 0x0010b981, 0x00f59e0b, 0x000c3a54, 0x0067e8f9

ui_chrome:
    dd XY(0, 0), WH(CARD_W, CARD_H)
    dw BOXC(P_CARD, P_BORDER)
    dd XY(0, 0), WH(CARD_W, 2)
    dw BOXC(P_SKY, P_NONE)
    dd XY(20, 62), WH(560, 2)
    dw BOXC(P_CYAN2, P_NONE)
    dd XY(20, 72), WH(560, 24)
    dw BOXC(P_PANEL, P_BORDER)
    dd XY(20, 374), WH(560, 16)
    dw BOXC(P_ROWDIM, P_BORDER)
    dd -1

ser_init_tbl:
    db 0xf9,0, 0xfb,0x80, 0xf8,3, 0xf9,0, 0xfb,3, 0xfa,1, 0xfc,0x0b

tbl_ps2:
    db 0x1c,ACT_BOOT, 0x01,ACT_ESC, 0x48,ACT_UP, 0x50,ACT_DOWN
    db 0x0b,ACT_0, 0x02,ACT_1, 0x03,ACT_2, 0x04,ACT_3
    db 0x2f,ACT_V, 0x1f,ACT_S, 0x23,ACT_H, 0x17,ACT_I, 0x13,ACT_REBOOT, 0x39,ACT_PAUSE, 0

tbl_ser:
    db 13,ACT_BOOT, 10,ACT_BOOT, '0',ACT_0, '1',ACT_1, '2',ACT_2, '3',ACT_3
    db 'V',ACT_V, 'S',ACT_S, 'H',ACT_H, 'I',ACT_I, 'R',ACT_REBOOT
    db 'K',ACT_UP, 'J',ACT_DOWN, ' ',ACT_PAUSE, 0

logo_h:  db 6, 12, 17, 12, 6
s_title: db 'VibeBoot 2.0', 0
s_sub:   db 'VibeOS Boot Mgr', 0
s_hw:    db 'RAM:%uM %ux%u %usec Snap:%u/3', 0
s_tgt:   db 'BOOT TARGETS', 0
s_arb:   db 'AUTO-ROLLBACK', 0
s_inf:   db 'SYSTEM & SNAPSHOTS [I]', 0
s_sr:    db '[%u] %s', 13, 10, 0
s_rs:    db '[%u] %s (%s) %us', 0
s_act:   db 'VibeOS Active', 0
s_emp:   db '(Empty)', 0
s_pnd:   db ' [UPD]', 0
s_flgs:  db '[V]Verbose:%s [S]Safe:%s [H]HiCon:%s', 0
s_on:    db 'ON ', 0
s_off:   db 'OFF', 0
s_hnt:   db '[I]Info [R]Reboot [V/S/H] [Enter]', 0
s_aut:   db 'Boot #%u in %us...', 0
s_psd:   db 'Paused [Enter]', 0
s_ld:    db 'Load #%u...', 0
s_i1:    db 'E820:%u FB:%x P:%u A:%u RB:#%u', 0
s_i3:    db '#%u LBA:%u S:%u CRC:%x', 0
s_sh:    db 13, 10, '%s', 13, 10, 0
s_sb:    db 'VB: slot=%u flags=%u', 13, 10, 0

; Preserve the eight-sector stage-one contract and VBKSPAN1 extent record.
times 4096-24-($-$$) db 0
db 'VBKSPAN1'
dd KERNEL_SECTORS, HEAD_SECTORS, TAIL_LBA, TAIL_END
