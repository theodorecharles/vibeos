; =============================================================================
; VibeOS Hybrid Bootable Live & Bare-Metal Installer Bootloader (iso_boot.asm)
; =============================================================================
; Unified 16-bit/32-bit BIOS bootloader supporting BOTH:
;   1) El Torito No-Emulation CD/DVD boot (ISO-9660, 2048-byte sectors)
;   2) USB Stick / Hard Disk Hybrid MBR boot (512-byte sectors at ISO LBA 0)
;
; Binary layout (4096 bytes = 8 x 512-byte sectors = 2 x 2048-byte ISO blocks):
;   0x000..0x007 : Far jump normalizing CS:IP to 0x0000:entry_stage0
;   0x008..0x03F : El Torito Boot Info Table (patched by xorriso in CD copy;
;                  zeroed in System Area MBR copy -> bi_pvd != 0 detects CD!)
;   0x040..0x07F : VibeOS ISO Boot Header ('VIBEISO1', stamped by build-iso.py)
;   0x080..0x1B7 : Stage 0 bootstrapper (loads remainder of iso_boot.bin)
;   0x1B8..0x1BD : MBR Disk Signature ('VIBE' + 0x0000)
;   0x1BE..0x1FD : MBR Partition Table (4 x 16B entries, populated by build-iso.py)
;   0x1FE..0x1FF : MBR Boot Signature (0x55 0xAA)
;   0x200..0xFFB : Stage 1 (serial, VGA boot menu, sector-size auto-detection
;                  via int 13h AH=48h + ISO-9660 PVD probe, A20, int 13h AH=42h
;                  kernel bounce loader -> 0x100000, CRC-32 verify, E820,
;                  VBE 32-bit XRGB8888, BOOTINFO setup, PM32 jump to kernel)
;   0xFFC..0xFFF : Tail integrity marker ('VST1')
;
; BOOTINFO ABI at 0x5000 (100% compatible with boot/stage2.asm + VibeOS kernel):
;   +0  (u32): magic            (0x31454256 'VBE1' or 0x31414756 'VGA1')
;   +4  (u32): framebuffer      (linear framebuffer physical address)
;   +8  (u32): pitch            (bytes per scanline)
;   +12 (u32): width            (pixels)
;   +16 (u32): height           (pixels)
;   +20 (u32): bpp              (32 for VBE XRGB8888, 8 for VGA fallback)
;   +24 (u32): memory_map_count (E820 entries at 0x6000, 24 bytes each)
;   +28 (u32): boot_drive       (zero-extended BIOS DL drive number)
;   +32 (u32): boot_flags       (0x08=INSTALLER, 0x04=LIVE, 0x01=SAFE)
;   +36 (u32): iso_magic        (0x4F534956 'VISO')
;   +40 (u32): iso_sector_size  (512 or 2048)
;   +44 (u32): kernel_bytes     (loaded kernel byte length)
;   +48 (u32): img_iso_lba      (2048-byte ISO LBA of VIBEOS/VIBEOS.IMG or 0)
;   +52 (u32): img_bytes        (byte length of VIBEOS/VIBEOS.IMG or 0)
; =============================================================================

[org 0x7c00]
[bits 16]

%define ISO_BOOT_SECTORS    8
%define ISO_BOOT_BYTES      (ISO_BOOT_SECTORS * 512)

%define BOOTINFO            0x5000
%define MODEINFO            0x5200
%define VBEINFO             0x5400
%define EDD_BUF             0x5600
%define E820INFO            0x6000
%define BOUNCE_SEG          0x1000
%define BOUNCE_PHYS         0x00010000
%define KERNEL_LOAD_ADDR    0x00100000
%define KERNEL_MAX_BYTES    0x00700000

%define BOOT_FLAG_SAFE      0x01
%define BOOT_FLAG_LIVE      0x04
%define BOOT_FLAG_INSTALLER 0x08

%define COM1_BASE           0x03F8

%ifndef VIDEO_WIDTH
%define VIDEO_WIDTH         1280
%endif
%ifndef VIDEO_HEIGHT
%define VIDEO_HEIGHT        800
%endif

; -----------------------------------------------------------------------------
; Offset 0x000..0x007: Entry stub normalizing CS:IP -> 0x0000:entry_stage0
; -----------------------------------------------------------------------------
start:
    cli
    jmp 0x0000:entry_stage0
times 8 - ($ - $$) db 0x90

; -----------------------------------------------------------------------------
; Offset 0x008..0x03F: El Torito Boot Info Table (56 bytes)
; Filled by xorriso -boot-info-table in ISO copy; left zero in MBR copy.
; -----------------------------------------------------------------------------
bi_pvd:         dd 0
bi_file:        dd 0
bi_length:      dd 0
bi_csum:        dd 0
bi_reserved:    times 10 dd 0

%if ($ - $$) != 0x40
%error "VIBEISO1 header must start at offset 0x40"
%endif

; -----------------------------------------------------------------------------
; Offset 0x040..0x07F: VibeOS ISO Boot Header (64 bytes)
; Stamped by scripts/build-iso.py in BOTH El Torito and Hybrid MBR copies.
; -----------------------------------------------------------------------------
hdr_magic:          db 'VIBEISO1'          ; +0x40
hdr_kernel_iso_lba: dd 0                   ; +0x48 (2048-byte ISO LBA)
hdr_kernel_bytes:   dd 0                   ; +0x4C
hdr_kernel_crc32:   dd 0                   ; +0x50
hdr_boot_iso_lba:   dd 0                   ; +0x54 (2048-byte ISO LBA)
hdr_boot_sec512:    dd ISO_BOOT_SECTORS    ; +0x58
hdr_video_w:        dw VIDEO_WIDTH         ; +0x5C
hdr_video_h:        dw VIDEO_HEIGHT        ; +0x5E
hdr_default_flags:  dd BOOT_FLAG_INSTALLER ; +0x60
hdr_img_iso_lba:    dd 0                   ; +0x64
hdr_img_bytes:      dd 0                   ; +0x68
hdr_timeout_sec:    dd 3                   ; +0x6C
hdr_reserved:       times 4 dd 0           ; +0x70..0x7F

%if ($ - $$) != 0x80
%error "Stage 0 code must start at offset 0x80"
%endif

; -----------------------------------------------------------------------------
; Offset 0x080..0x1B7: Stage 0 Bootstrap (runs inside first 512 bytes)
; -----------------------------------------------------------------------------
entry_stage0:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    sti
    mov [boot_drive], dl

    ; Distinguish El Torito CD-ROM boot (bi_pvd != 0) from USB/HDD MBR boot (bi_pvd == 0).
    cmp dword [bi_pvd], 0
    jne .el_torito_load

.mbr_load:
    mov byte [boot_is_cd], 0
    mov eax, [hdr_boot_sec512]
    dec eax
    jz .verify_tail
    mov [s0_dap_count], ax
    mov word [s0_dap_off], 0x7e00
    mov word [s0_dap_seg], 0x0000
    mov dword [s0_dap_lba_lo], 1
    mov dword [s0_dap_lba_hi], 0
    call stage0_read
    jmp .verify_tail

.el_torito_load:
    mov byte [boot_is_cd], 1
    ; BIOS loaded 1 CD block (2048 bytes = 0x7C00..0x83FF via -boot-load-size 4).
    ; Load any remaining 2048-byte blocks of iso_boot.bin into 0x8400+.
    mov eax, [hdr_boot_sec512]
    add eax, 3
    shr eax, 2
    dec eax
    jz .verify_tail
    mov [s0_dap_count], ax
    mov word [s0_dap_off], 0x8400
    mov word [s0_dap_seg], 0x0000
    mov eax, [bi_file]
    inc eax
    mov [s0_dap_lba_lo], eax
    mov dword [s0_dap_lba_hi], 0
    call stage0_read

.verify_tail:
    cmp dword [stage1_tail_magic], 'VST1'
    jne stage0_fail
    jmp stage1_entry

stage0_read:
    mov cx, 3
.retry:
    push cx
    mov byte [s0_dap_size], 0x10
    mov byte [s0_dap_zero], 0
    mov si, s0_dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    pop cx
    jnc .ok
    ; Reset disk controller before retrying.
    push cx
    xor ax, ax
    mov dl, [boot_drive]
    int 0x13
    pop cx
    loop .retry
    jmp stage0_fail
.ok:
    ret

stage0_fail:
    mov si, msg_s0_fail
.puts:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    jmp .puts
.halt:
    cli
    hlt
    jmp .halt

boot_drive:     db 0
boot_is_cd:     db 0
msg_s0_fail:    db 'VibeOS ISO: stage0 load failed', 0

align 4
s0_dap:
s0_dap_size:    db 0x10
s0_dap_zero:    db 0
s0_dap_count:   dw 0
s0_dap_off:     dw 0
s0_dap_seg:     dw 0
s0_dap_lba_lo:  dd 0
s0_dap_lba_hi:  dd 0

%if ($ - $$) > 0x1B8
%error "Stage 0 overflowed into MBR disk signature / partition table!"
%endif

times 0x1B8 - ($ - $$) db 0
mbr_disk_sig:   dd 0x45424956              ; 'VIBE' NT disk signature
mbr_reserved:   dw 0
mbr_partitions: times 64 db 0              ; 4 x 16B entries (filled by build-iso.py)
dw 0xAA55                                  ; MBR boot signature

%if ($ - $$) != 0x200
%error "Sector 0 must be exactly 512 bytes"
%endif

; =============================================================================
; Offset 0x200 (0x7E00): Stage 1 Universal ISO / USB Bootloader
; =============================================================================
stage1_entry:
    ; Clear BOOTINFO region (0x5000..0x503F) cleanly.
    mov di, BOOTINFO
    xor ax, ax
    mov cx, 32
    rep stosw

    call serial_init
    call detect_sector_size
    call boot_menu
    call enable_a20
    call load_kernel
    call verify_kernel_crc
    call memory_map

    ; Populate extended BOOTINFO fields before switching into VBE graphics mode.
    movzx eax, byte [boot_drive]
    mov [BOOTINFO + 28], eax
    mov eax, [boot_flags]
    mov [BOOTINFO + 32], eax
    mov dword [BOOTINFO + 36], 0x4F534956  ; 'VISO'
    movzx eax, word [sector_size]
    mov [BOOTINFO + 40], eax
    mov eax, [hdr_kernel_bytes]
    mov [BOOTINFO + 44], eax
    mov eax, [hdr_img_iso_lba]
    mov [BOOTINFO + 48], eax
    mov eax, [hdr_img_bytes]
    mov [BOOTINFO + 52], eax

    mov si, msg_entering
    call serial_puts

    call setup_video

    ; Enter 32-bit protected mode and hand off to VibeOS kernel at 0x100000.
    cli
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:protected_start

; -----------------------------------------------------------------------------
; COM1 Serial Initialization (115200 baud, 8N1) & Output Helpers
; -----------------------------------------------------------------------------
serial_init:
    mov dx, COM1_BASE + 1
    xor al, al
    out dx, al                             ; Disable interrupts
    mov dx, COM1_BASE + 3
    mov al, 0x80
    out dx, al                             ; Enable DLAB
    mov dx, COM1_BASE + 0
    mov al, 0x01
    out dx, al                             ; Divisor low = 1 (115200 baud)
    mov dx, COM1_BASE + 1
    xor al, al
    out dx, al                             ; Divisor high = 0
    mov dx, COM1_BASE + 3
    mov al, 0x03
    out dx, al                             ; 8N1
    mov dx, COM1_BASE + 2
    mov al, 0xC7
    out dx, al                             ; Enable & clear FIFO
    mov dx, COM1_BASE + 4
    mov al, 0x0B
    out dx, al                             ; IRQs enabled, RTS/DSR set
    ret

; AL = byte to transmit over COM1
serial_putc:
    push ax
    push cx
    push dx
    mov ah, al
    mov cx, 0xFFFF
    mov dx, COM1_BASE + 5
.wait:
    in al, dx
    test al, 0x20
    jnz .send
    loop .wait
.send:
    mov dx, COM1_BASE
    mov al, ah
    out dx, al
    pop dx
    pop cx
    pop ax
    ret

; DS:SI = NUL-terminated string -> COM1
serial_puts:
    push ax
    push si
.loop:
    lodsb
    test al, al
    jz .done
    cmp al, 10
    jne .emit
    push ax
    mov al, 13
    call serial_putc
    pop ax
.emit:
    call serial_putc
    jmp .loop
.done:
    pop si
    pop ax
    ret

; DS:SI = NUL-terminated string -> BIOS VGA teletype AND COM1
both_puts:
    push ax
    push bx
    push si
.loop:
    lodsb
    test al, al
    jz .done
    cmp al, 10
    jne .out
    push ax
    mov al, 13
    call serial_putc
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    pop ax
.out:
    call serial_putc
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    jmp .loop
.done:
    pop si
    pop bx
    pop ax
    ret

; Print unsigned 32-bit EAX in hex (8 chars) to both VGA and COM1
both_put_hex32:
    push eax
    push bx
    push cx
    mov cx, 8
.nib:
    rol eax, 4
    push eax
    and al, 0x0f
    add al, '0'
    cmp al, '9'
    jbe .emit
    add al, 7
.emit:
    call serial_putc
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    pop eax
    loop .nib
    pop cx
    pop bx
    pop eax
    ret

; Print unsigned 16-bit AX in decimal to both VGA and COM1
both_put_u16:
    push ax
    push bx
    push cx
    push dx
    xor cx, cx
    mov bx, 10
.div:
    xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .div
.pop:
    pop ax
    add al, '0'
    call serial_putc
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    loop .pop
    pop dx
    pop cx
    pop bx
    pop ax
    ret

; -----------------------------------------------------------------------------
; Sector Size Auto-Detection: int 13h AH=48h + ISO-9660 PVD '\x01CD001' Probe
; -----------------------------------------------------------------------------
detect_sector_size:
    ; Choose initial candidate from boot method.
    mov ax, 512
    cmp byte [boot_is_cd], 0
    je .query_edd
    mov ax, 2048
.query_edd:
    mov [sector_size], ax

    ; Clear 30-byte EDD Drive Parameters buffer and query int 13h AH=48h.
    mov di, EDD_BUF
    xor ax, ax
    mov cx, 15
    rep stosw
    mov word [EDD_BUF], 0x001e
    mov ah, 0x48
    mov dl, [boot_drive]
    mov si, EDD_BUF
    int 0x13
    jc .probe
    mov ax, [EDD_BUF + 0x18]               ; Bytes per sector
    cmp ax, 2048
    je .use_edd
    cmp ax, 512
    jne .probe
.use_edd:
    mov [sector_size], ax

.probe:
    ; Verify by probing ISO-9660 Primary Volume Descriptor at byte 32768.
    mov ax, [sector_size]
    call probe_pvd
    jnc .done
    ; Candidate did not yield '\x01CD001' — try the opposite sector size.
    mov ax, [sector_size]
    xor ax, (512 ^ 2048)
    call probe_pvd
    jc .done                               ; Keep initial candidate if both fail
    mov [sector_size], ax
.done:
    ret

; AX = candidate sector size (512 or 2048). Returns CF=0 if PVD matches.
probe_pvd:
    push ax
    push es
    mov dword [s0_dap_lba_hi], 0
    cmp ax, 2048
    je .lba16
    mov dword [s0_dap_lba_lo], 64          ; 64 * 512 = 32768
    jmp .do_read
.lba16:
    mov dword [s0_dap_lba_lo], 16          ; 16 * 2048 = 32768
.do_read:
    mov byte [s0_dap_size], 0x10
    mov byte [s0_dap_zero], 0
    mov word [s0_dap_count], 1
    mov word [s0_dap_off], 0x0000
    mov word [s0_dap_seg], BOUNCE_SEG
    mov si, s0_dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jc .fail
    mov ax, BOUNCE_SEG
    mov es, ax
    cmp byte [es:0], 0x01
    jne .fail
    cmp dword [es:1], 'CD00'
    jne .fail
    cmp byte [es:5], '1'
    jne .fail
    clc
    pop es
    pop ax
    ret
.fail:
    stc
    pop es
    pop ax
    ret

; -----------------------------------------------------------------------------
; Interactive VGA + Serial Boot Menu
;   [1] Install VibeOS to Hard Disk  -> BOOT_FLAG_INSTALLER (0x08)
;   [2] Try VibeOS Live              -> BOOT_FLAG_LIVE      (0x04)
;   [3] Safe Mode Installer          -> BOOT_FLAG_INSTALLER | BOOT_FLAG_SAFE (0x09)
; -----------------------------------------------------------------------------
boot_menu:
    ; Set clean 80x25 VGA color text mode.
    mov ax, 0x0003
    int 0x10
    ; Hide cursor cleanly while showing banner.
    mov ah, 0x01
    mov cx, 0x2607
    int 0x10

    mov byte [menu_choice], 1
    mov eax, [hdr_timeout_sec]
    mov [menu_secs], ax

    ; Print crisp banner to serial once.
    mov si, msg_banner_top
    call serial_puts
    mov si, msg_media_cd
    cmp word [sector_size], 2048
    je .ser_media
    mov si, msg_media_usb
.ser_media:
    call serial_puts
    mov si, msg_ser_choices
    call serial_puts

    call draw_menu_screen

    ; Instant boot if timeout == 0.
    cmp word [menu_secs], 0
    je .apply_choice

    ; Record starting BIOS tick (0x0040:0x006C, 18.2 Hz).
    push es
    mov ax, 0x0040
    mov es, ax
    mov eax, [es:0x006c]
    pop es
    mov [last_tick], eax
    mov byte [timer_paused], 0

.poll_loop:
    ; 1) Poll BIOS keyboard buffer (non-blocking).
    mov ah, 0x01
    int 0x16
    jz .check_serial
    xor ah, ah
    int 0x16
    cmp al, '1'
    je .pick_1
    cmp al, '2'
    je .pick_2
    cmp al, '3'
    je .pick_3
    cmp al, 0x0d                           ; Enter
    je .apply_choice
    cmp al, ' '
    je .pause_timer
    cmp ah, 0x48                           ; Up arrow
    je .move_up
    cmp ah, 0x50                           ; Down arrow
    je .move_down
    jmp .check_serial

.check_serial:
    ; 2) Poll COM1 RX so headless serial sessions can also choose [1]/[2]/[3].
    mov dx, COM1_BASE + 5
    in al, dx
    test al, 0x01
    jz .check_timer
    mov dx, COM1_BASE
    in al, dx
    cmp al, '1'
    je .pick_1
    cmp al, '2'
    je .pick_2
    cmp al, '3'
    je .pick_3
    cmp al, 0x0d
    je .apply_choice
    cmp al, 0x0a
    je .apply_choice
    jmp .check_timer

.pick_1:
    mov byte [menu_choice], 1
    jmp .apply_choice
.pick_2:
    mov byte [menu_choice], 2
    jmp .apply_choice
.pick_3:
    mov byte [menu_choice], 3
    jmp .apply_choice
.move_up:
    mov byte [timer_paused], 1
    cmp byte [menu_choice], 1
    jbe .redraw
    dec byte [menu_choice]
    jmp .redraw
.move_down:
    mov byte [timer_paused], 1
    cmp byte [menu_choice], 3
    jae .redraw
    inc byte [menu_choice]
    jmp .redraw
.pause_timer:
    mov byte [timer_paused], 1
.redraw:
    call draw_menu_screen
    jmp .poll_loop

.check_timer:
    cmp byte [timer_paused], 0
    jne .wait_idle
    push es
    mov ax, 0x0040
    mov es, ax
    mov eax, [es:0x006c]
    pop es
    sub eax, [last_tick]
    cmp eax, 18                            ; ~1 second
    jb .wait_idle
    add dword [last_tick], 18
    dec word [menu_secs]
    call draw_menu_screen
    cmp word [menu_secs], 0
    je .apply_choice

.wait_idle:
    hlt
    jmp .poll_loop

.apply_choice:
    ; Restore visible text cursor and position below the menu box.
    mov ah, 0x01
    mov cx, 0x0607
    int 0x10
    mov ah, 0x02
    xor bh, bh
    mov dx, 0x1100                         ; Row 17, Col 0
    int 0x10

    mov eax, [hdr_default_flags]
    cmp byte [menu_choice], 2
    je .mode_live
    cmp byte [menu_choice], 3
    je .mode_safe
    ; Mode 1: Install VibeOS to Hard Disk
    mov eax, BOOT_FLAG_INSTALLER
    mov si, msg_sel_install
    jmp .set_flags
.mode_live:
    mov eax, BOOT_FLAG_LIVE
    mov si, msg_sel_live
    jmp .set_flags
.mode_safe:
    mov eax, (BOOT_FLAG_INSTALLER | BOOT_FLAG_SAFE)
    mov si, msg_sel_safe
.set_flags:
    mov [boot_flags], eax
    call both_puts
    ret

; Draw the VGA 80x25 styled menu screen using direct text buffer 0xB800.
draw_menu_screen:
    pusha
    push es
    mov ax, 0xb800
    mov es, ax
    ; Clear top 17 rows with deep slate background (attr 0x1F header / 0x07 body).
    xor di, di
    mov ax, 0x0720
    mov cx, 80 * 17
    rep stosw
    ; Paint top 3 rows with VibeOS accent header bar (blue bg, bright white fg).
    xor di, di
    mov ax, 0x1f20
    mov cx, 80 * 3
    rep stosw

    ; Title text centered at row 1, col 23 (34 chars wide on 80-col VGA).
    mov si, str_title
    mov di, (1 * 80 + 23) * 2
    mov ah, 0x1f
    call vga_put_str

    ; Medium & kernel info at row 4, col 4.
    mov si, str_medium_lbl
    mov di, (4 * 80 + 4) * 2
    mov ah, 0x0b
    call vga_put_str
    mov si, str_medium_cd
    cmp word [sector_size], 2048
    je .med_draw
    mov si, str_medium_usb
.med_draw:
    mov ah, 0x0f
    call vga_put_str

    ; Subtitle at row 6, col 4.
    mov si, str_prompt_hdr
    mov di, (6 * 80 + 4) * 2
    mov ah, 0x07
    call vga_put_str

    ; Menu Option 1 (row 8)
    mov bl, 1
    mov si, str_opt1
    mov di, (8 * 80 + 6) * 2
    call draw_menu_item

    ; Menu Option 2 (row 10)
    mov bl, 2
    mov si, str_opt2
    mov di, (10 * 80 + 6) * 2
    call draw_menu_item

    ; Menu Option 3 (row 12)
    mov bl, 3
    mov si, str_opt3
    mov di, (12 * 80 + 6) * 2
    call draw_menu_item

    ; Footer hint / countdown at row 15, col 4.
    mov di, (15 * 80 + 4) * 2
    mov ah, 0x08
    mov si, str_footer
    call vga_put_str
    cmp byte [timer_paused], 0
    jne .paused_lbl
    mov si, str_auto_pre
    mov ah, 0x0e
    call vga_put_str
    ; Print menu_secs (0..99) cleanly.
    mov ax, [menu_secs]
    mov bl, 10
    div bl                                 ; AL = tens, AH = ones
    test al, al
    jz .ones_only
    add al, '0'
    push ax
    mov ah, 0x0e
    stosw
    pop ax
.ones_only:
    mov al, ah
    add al, '0'
    mov ah, 0x0e
    stosw
    mov al, 's'
    stosw
    jmp .done_draw
.paused_lbl:
    mov si, str_paused
    mov ah, 0x0e
    call vga_put_str
.done_draw:
    pop es
    popa
    ret

; BL = item index (1..3), SI = label, DI = VGA offset
draw_menu_item:
    mov ah, 0x07
    mov al, ' '
    cmp bl, [menu_choice]
    jne .not_sel
    ; Highlight selected row bar (68 cols wide, cyan bg, black fg).
    push di
    push cx
    mov ax, 0x3020
    mov cx, 68
    rep stosw
    pop cx
    pop di
    mov ah, 0x30
    mov al, '>'
.not_sel:
    stosw
    mov al, ' '
    stosw
    call vga_put_str
    ret

; Write NUL-terminated DS:SI to ES:DI with attribute AH
vga_put_str:
.next:
    lodsb
    test al, al
    jz .done
    stosw
    jmp .next
.done:
    ret

; -----------------------------------------------------------------------------
; Enable A20 Gate (Test -> BIOS 0x2401 -> Fast A20 0x92 -> 8042 KBC)
; -----------------------------------------------------------------------------
enable_a20:
    call test_a20
    jnz .ok
    ; Method 1: BIOS int 15h AX=2401h
    mov ax, 0x2401
    int 0x15
    call test_a20
    jnz .ok
    ; Method 2: Fast A20 port 0x92
    in al, 0x92
    or al, 0x02
    and al, 0xfe
    out 0x92, al
    call test_a20
    jnz .ok
    ; Method 3: 8042 Keyboard Controller
    call .kbc_wait
    mov al, 0xd1
    out 0x64, al
    call .kbc_wait
    mov al, 0xdf
    out 0x60, al
    call .kbc_wait
.ok:
    ret
.kbc_wait:
    mov cx, 0xffff
.kw:
    in al, 0x64
    test al, 0x02
    jz .kw_done
    loop .kw
.kw_done:
    ret

; Returns ZF=0 if A20 is enabled, ZF=1 if memory wraps at 1 MiB.
test_a20:
    push ds
    push es
    xor ax, ax
    mov ds, ax
    not ax
    mov es, ax
    mov al, [ds:0x0500]
    push ax
    mov al, [es:0x0510]
    push ax
    mov byte [ds:0x0500], 0x00
    mov byte [es:0x0510], 0xff
    cmp byte [ds:0x0500], 0xff
    pop ax
    mov [es:0x0510], al
    pop ax
    mov [ds:0x0500], al
    pop es
    pop ds
    ret

; -----------------------------------------------------------------------------
; Load kernel.bin from ISO/USB via int 13h AH=42h -> Bounce 0x10000 -> 0x100000
; -----------------------------------------------------------------------------
load_kernel:
    mov eax, [hdr_kernel_bytes]
    test eax, eax
    jz .bad_hdr
    cmp eax, KERNEL_MAX_BYTES
    ja .bad_hdr
    mov [rem_bytes], eax

    mov eax, [hdr_kernel_iso_lba]
    test eax, eax
    jz .bad_hdr

    ; Convert 2048-byte ISO LBA and configure chunk geometry for detected sector size.
    cmp word [sector_size], 2048
    je .geom_2048
    shl eax, 2                             ; 1 ISO block = 4 x 512-byte sectors
    mov word [chunk_max_sec], 64           ; 64 * 512 = 32 KiB
    jmp .geom_ready
.geom_2048:
    mov word [chunk_max_sec], 16           ; 16 * 2048 = 32 KiB
.geom_ready:
    mov [cur_lba], eax
    mov dword [dest_phys], KERNEL_LOAD_ADDR
    mov byte [dot_cnt], 0

    mov si, msg_loading
    call both_puts
    mov eax, [hdr_kernel_bytes]
    add eax, 1023
    shr eax, 10
    call both_put_u16
    mov si, msg_kib
    call both_puts

.chunk_loop:
    mov eax, [rem_bytes]
    test eax, eax
    jz .done

    ; Sectors needed for remaining bytes: ceil(rem_bytes / sector_size).
    movzx ebx, word [sector_size]
    lea eax, [eax + ebx - 1]
    xor edx, edx
    div ebx
    ; Clamp to chunk_max_sec (<= 32 KiB).
    movzx ecx, word [chunk_max_sec]
    cmp eax, ecx
    jbe .cnt_ok
    mov eax, ecx
.cnt_ok:
    mov [req_sec], ax

    ; Read req_sec sectors into 0x1000:0x0000 with retry + 1-sector fallback.
    call read_bounce_chunk

    ; Compute actual bytes to copy: min(req_sec * sector_size, rem_bytes).
    movzx eax, word [req_sec]
    movzx ebx, word [sector_size]
    mul ebx
    cmp eax, [rem_bytes]
    jbe .len_ok
    mov eax, [rem_bytes]
.len_ok:
    mov [copy_len], eax
    call copy_bounce_to_high

    ; Advance LBA and decrement remaining bytes.
    movzx eax, word [req_sec]
    add [cur_lba], eax
    mov eax, [copy_len]
    sub [rem_bytes], eax

    ; Print a progress dot every 4 chunks (~128 KiB).
    inc byte [dot_cnt]
    test byte [dot_cnt], 0x03
    jnz .chunk_loop
    mov al, '.'
    call serial_putc
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    jmp .chunk_loop

.done:
    mov si, msg_ok_nl
    call both_puts
    ret

.bad_hdr:
    mov si, msg_bad_hdr
    jmp fatal_error

; Read [req_sec] sectors from [cur_lba] into BOUNCE_SEG:0x0000.
; Automatically retries with disk reset and falls back to 1-sector reads on error.
read_bounce_chunk:
    mov cx, 3
.try_read:
    push cx
    mov byte [s0_dap_size], 0x10
    mov byte [s0_dap_zero], 0
    mov ax, [req_sec]
    mov [s0_dap_count], ax
    mov word [s0_dap_off], 0x0000
    mov word [s0_dap_seg], BOUNCE_SEG
    mov eax, [cur_lba]
    mov [s0_dap_lba_lo], eax
    mov dword [s0_dap_lba_hi], 0
    mov si, s0_dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    pop cx
    jnc .ok
    push cx
    xor ax, ax
    mov dl, [boot_drive]
    int 0x13
    pop cx
    loop .try_read
    ; If multi-sector transfer failed on a picky BIOS, drop permanently to 1 sector.
    cmp word [req_sec], 1
    je .disk_err
    mov word [chunk_max_sec], 1
    mov word [req_sec], 1
    jmp read_bounce_chunk
.ok:
    ret
.disk_err:
    mov si, msg_read_err
    jmp fatal_error

; Copy [copy_len] bytes from 0x10000 to [dest_phys] via a clean PM32 bounce.
copy_bounce_to_high:
    pushad
    cli
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:.pm32

[bits 32]
.pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov esi, BOUNCE_PHYS
    mov edi, [dest_phys]
    mov ecx, [copy_len]
    mov edx, ecx
    shr ecx, 2
    cld
    rep movsd
    mov ecx, edx
    and ecx, 3
    rep movsb
    mov [dest_phys], edi
    jmp 0x18:.pm16

[bits 16]
.pm16:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov eax, cr0
    and eax, 0xfffffffe
    mov cr0, eax
    jmp 0x0000:.rm16

.rm16:
    xor ax, ax
    mov ds, ax
    mov es, ax
    sti
    popad
    ret

; -----------------------------------------------------------------------------
; Verify IEEE 802.3 CRC-32 of Loaded Kernel in Extended Memory (0x100000+)
; -----------------------------------------------------------------------------
verify_kernel_crc:
    cmp dword [hdr_kernel_crc32], 0
    je .skip
    pushad
    cli
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:.crc_pm32

[bits 32]
.crc_pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov esi, KERNEL_LOAD_ADDR
    mov ecx, [hdr_kernel_bytes]
    mov eax, 0xffffffff
.crc_byte:
    test ecx, ecx
    jz .crc_done
    movzx edx, byte [esi]
    inc esi
    xor eax, edx
    mov bl, 8
.crc_bit:
    shr eax, 1
    jnc .crc_no_poly
    xor eax, 0xedb88320
.crc_no_poly:
    dec bl
    jnz .crc_bit
    dec ecx
    jmp .crc_byte
.crc_done:
    not eax
    mov [computed_crc], eax
    jmp 0x18:.crc_pm16

[bits 16]
.crc_pm16:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov eax, cr0
    and eax, 0xfffffffe
    mov cr0, eax
    jmp 0x0000:.crc_rm16

.crc_rm16:
    xor ax, ax
    mov ds, ax
    mov es, ax
    sti
    popad

    mov eax, [computed_crc]
    cmp eax, [hdr_kernel_crc32]
    jne .mismatch
    mov si, msg_crc_ok
    call both_puts
    mov eax, [computed_crc]
    call both_put_hex32
    mov si, msg_nl
    call both_puts
.skip:
    ret

.mismatch:
    mov si, msg_crc_fail
    call both_puts
    mov eax, [computed_crc]
    call both_put_hex32
    mov si, msg_expected
    call both_puts
    mov eax, [hdr_kernel_crc32]
    call both_put_hex32
    mov si, msg_nl
    call both_puts
    mov si, msg_halt
    jmp fatal_error

fatal_error:
    call both_puts
.halt:
    cli
    hlt
    jmp .halt

; -----------------------------------------------------------------------------
; E820 Memory Map Discovery (identical layout to boot/stage2.asm -> 0x6000)
; -----------------------------------------------------------------------------
memory_map:
    xor ax, ax
    mov es, ax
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
    cmp di, E820INFO + 24 * 64
    jae .done
    test ebx, ebx
    jnz .next
.done:
    ret

; -----------------------------------------------------------------------------
; VBE 32-bit XRGB8888 Video Discovery & Mode Set (matches boot/stage2.asm)
; -----------------------------------------------------------------------------
setup_video:
    mov dword [VBEINFO], 'VBE2'
    mov ax, 0x4f00
    mov di, VBEINFO
    int 0x10
    cmp ax, 0x004f
    jne .vga

    ; Populate primary preference from header, or start at 1024x768 in Safe Mode.
    mov ax, [hdr_video_w]
    mov [vbe_prefs], ax
    mov ax, [hdr_video_h]
    mov [vbe_prefs + 2], ax
    mov si, vbe_prefs
    test dword [boot_flags], BOOT_FLAG_SAFE
    jz .pref
    mov si, vbe_prefs_safe
.pref:
    mov ax, [si]
    test ax, ax
    jz .vga
    mov [wanted_w], ax
    mov ax, [si + 2]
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
    cmp byte [MODEINFO + 0x1b], 6          ; Direct Color
    jne .mode
    cmp byte [MODEINFO + 0x19], 32         ; 32 bpp
    jne .mode
    ; Kernel native framebuffer is XRGB8888.
    cmp word [MODEINFO + 0x1f], 0x1008
    jne .mode
    cmp word [MODEINFO + 0x21], 0x0808
    jne .mode
    cmp word [MODEINFO + 0x23], 0x0008
    jne .mode
    mov ax, [wanted_w]
    cmp ax, [MODEINFO + 0x12]
    jne .mode
    mov ax, [wanted_h]
    cmp ax, [MODEINFO + 0x14]
    jne .mode
    mov bx, [mode_num]
    or bx, 0x4000
    mov ax, 0x4f02
    int 0x10
    cmp ax, 0x004f
    jne .next_pref
    mov dword [BOOTINFO], 0x31454256       ; 'VBE1'
    mov eax, [MODEINFO + 0x28]
    mov [BOOTINFO + 4], eax
    movzx eax, word [MODEINFO + 0x10]
    mov [BOOTINFO + 8], eax
    movzx eax, word [MODEINFO + 0x12]
    mov [BOOTINFO + 12], eax
    movzx eax, word [MODEINFO + 0x14]
    mov [BOOTINFO + 16], eax
    mov dword [BOOTINFO + 20], 32
    ret
.next_pref:
    mov si, [pref_ptr]
    jmp .pref
.vga:
    mov ax, 0x13
    int 0x10
    mov dword [BOOTINFO], 0x31414756       ; 'VGA1'
    mov dword [BOOTINFO + 4], 0x000a0000
    mov dword [BOOTINFO + 8], 320
    mov dword [BOOTINFO + 12], 320
    mov dword [BOOTINFO + 16], 200
    mov dword [BOOTINFO + 20], 8
    ret

; -----------------------------------------------------------------------------
; 32-bit Protected Mode Handoff to VibeOS Kernel at 0x100000
; -----------------------------------------------------------------------------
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
    ; Enable x87 FPU (matches boot/stage2.asm).
    mov eax, cr0
    and eax, 0xfffffff3
    or eax, 2
    mov cr0, eax
    fninit
    mov eax, KERNEL_LOAD_ADDR
    jmp eax

; -----------------------------------------------------------------------------
; GDT & Data Tables
; -----------------------------------------------------------------------------
align 8
gdt:
    dq 0                                   ; 0x00: Null
    dq 0x00cf9a000000ffff                  ; 0x08: 32-bit flat code (0..4GB)
    dq 0x00cf92000000ffff                  ; 0x10: 32-bit flat data (0..4GB)
    dq 0x00009a000000ffff                  ; 0x18: 16-bit code (0..64KB)
    dq 0x000092000000ffff                  ; 0x20: 16-bit data (0..64KB)
gdtr:
    dw $ - gdt - 1
    dd gdt

vbe_prefs:
    dw VIDEO_WIDTH, VIDEO_HEIGHT
    dw 1280, 720
vbe_prefs_safe:
    dw 1024, 768
    dw 800, 600
    dw 640, 480
    dw 0, 0

; Runtime state
sector_size:    dw 512
chunk_max_sec:  dw 64
req_sec:        dw 0
menu_secs:      dw 3
wanted_w:       dw 0
wanted_h:       dw 0
pref_ptr:       dw 0
mode_ptr:       dw 0
mode_num:       dw 0
scan_count:     dw 0
menu_choice:    db 1
timer_paused:   db 0
dot_cnt:        db 0
                db 0
last_tick:      dd 0
cur_lba:        dd 0
rem_bytes:      dd 0
copy_len:       dd 0
dest_phys:      dd 0
computed_crc:   dd 0
boot_flags:     dd BOOT_FLAG_INSTALLER

; Strings
str_title:      db 'VibeOS Live & Bare-Metal Installer', 0
str_medium_lbl: db 'Medium: ', 0
str_medium_cd:  db 'El Torito CD/DVD (2048B)', 0
str_medium_usb: db 'USB/HDD Hybrid MBR (512B)', 0
str_prompt_hdr: db 'Select mode (Up/Down or 1-3, Enter):', 0
str_opt1:       db '[1] Install VibeOS to Hard Disk  (Installer)', 0
str_opt2:       db '[2] Try VibeOS Live              (Live Desktop)', 0
str_opt3:       db '[3] Safe Mode Installer          (1024x768 VBE)', 0
str_footer:     db 'Space: pause  |  ', 0
str_auto_pre:   db 'Boot in ', 0
str_paused:     db 'Paused (Enter)', 0

msg_banner_top: db 10, '=== VibeOS Live & Bare-Metal Installer ===', 10, 'Medium: ', 0
msg_media_cd:   db 'El Torito CD/DVD (2048B)', 10, 0
msg_media_usb:  db 'USB/HDD Hybrid MBR (512B)', 10, 0
msg_ser_choices:
    db ' [1] Install VibeOS  [2] Live  [3] Safe Mode', 10, 0
msg_sel_install: db 'Mode: [1] Install VibeOS (flags=0x08)', 10, 0
msg_sel_live:    db 'Mode: [2] Try VibeOS Live (flags=0x04)', 10, 0
msg_sel_safe:    db 'Mode: [3] Safe Mode Installer (flags=0x09)', 10, 0
msg_loading:     db 'Loading kernel (', 0
msg_kib:         db ' KiB)', 0
msg_ok_nl:       db ' OK', 10, 0
msg_crc_ok:      db 'CRC32 OK: 0x', 0
msg_crc_fail:    db 'ERR: CRC32 mismatch! got 0x', 0
msg_expected:    db ' exp 0x', 0
msg_nl:          db 10, 0
msg_entering:    db 'VBE + PM32 -> 0x100000', 10, 0
msg_bad_hdr:     db 'ERR: Bad VIBEISO1 header', 10, 0
msg_read_err:    db 'ERR: BIOS int 13h read failed', 10, 0
msg_halt:        db 'Halted. Check ISO/USB media.', 10, 0

%if ($ - $$) > (ISO_BOOT_BYTES - 4)
%error "iso_boot.asm exceeded 4096-byte ISO_BOOT_BYTES budget!"
%endif

times (ISO_BOOT_BYTES - 4) - ($ - $$) db 0
stage1_tail_magic: db 'VST1'
