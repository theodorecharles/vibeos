# VibeOS Agent Engineering Handbook

Deep technical reference for AI coding agents and systems engineers modifying VibeOS. For top-level guardrails and build/test commands, see [`AGENTS.md`](../AGENTS.md). For exact sector LBAs, see [`DISK-LAYOUT.md`](DISK-LAYOUT.md). For symptom-based repair steps, see [`TROUBLESHOOTING.md`](TROUBLESHOOTING.md).

---

## 1. Exact Physical Memory Map

Every fixed physical region below is verified against [`boot/stage2.asm`](../boot/stage2.asm), [`boot/iso_boot.asm`](../boot/iso_boot.asm), [`kernel/linker.ld`](../kernel/linker.ld), [`kernel/kernel.c`](../kernel/kernel.c), [`kernel/net/picture.c`](../kernel/net/picture.c), [`kernel/wallpaper.inc`](../kernel/wallpaper.inc), [`kernel/gpu/desktop.inc`](../kernel/gpu/desktop.inc), [`kernel/x64/canvas.inc`](../kernel/x64/canvas.inc), [`kernel/x64/enter.h`](../kernel/x64/enter.h), [`kernel/x64/process.inc`](../kernel/x64/process.inc), and [`kernel/telemetry.inc`](../kernel/telemetry.inc) (`debug mem`).

### Low-Memory Boot Handoff (`< 1 MiB`)

| Physical Address | Size | Owner / Contents |
| --- | ---: | --- |
| `0x00005000`–`0x0000503F` | 64 B | `BOOTINFO` handoff structure (see field table below) |
| `0x00005200`–`0x000053FF` | 512 B | VBE `MODEINFO` scratch buffer |
| `0x00005400`–`0x000055FF` | 512 B | VBE `VBEINFO` controller info scratch buffer |
| `0x00005600`–`0x000057FF` | 512 B | BIOS EDD drive parameter buffer (`iso_boot.asm` only) |
| `0x00005800`–`0x000059FF` | 512 B | `SNAPBUF` — VibeBoot 2.0 `SNAP_META_LBA` sector buffer (`stage2.asm`) |
| `0x00005A00`–`0x00005AFF` | 256 B | `STATE` — VibeBoot 2.0 zero-binary-cost runtime state (`stage2.asm`) |
| `0x00006000`–`0x000065FF` | 1,536 B | `E820INFO` — up to 64 × 24-byte BIOS `INT 15h/E820` memory ranges |
| `0x00007C00`–`0x00007DFF` | 512 B | Stage 1 MBR boot sector (`boot.asm`) or ISO Stage 0 (`iso_boot.asm`) |
| `0x00008000`–`0x00008FFF` | 4 KiB | Stage 2 loader (`stage2.bin`, 8 sectors) |
| `0x00010000`–`0x0001FFFF` | 64 KiB | Real-mode kernel load bounce buffer (`iso_boot.asm` only) |

#### `BOOTINFO` Struct Layout (`0x5000`)

| Offset | Field (`stage2.asm` Disk Boot) | Field (`iso_boot.asm` Live/Installer ISO Boot) |
| --- | --- | --- |
| `+0` (`u32`) | `magic`: `0x31454256` (`'VBE1'`) or `0x31414756` (`'VGA1'`) | Same (`'VBE1'` or `'VGA1'`) |
| `+4` (`u32`) | `framebuffer` linear physical address | Same |
| `+8` (`u32`) | `pitch` (bytes per scanline) | Same |
| `+12` (`u32`) | `width` (pixels, `320..1920`) | Same |
| `+16` (`u32`) | `height` (pixels, `200..1080`) | Same |
| `+20` (`u32`) | `bpp` (`32` for XRGB8888 VBE, `8` for VGA fallback) | Same |
| `+24` (`u32`) | `memory_map_count` (E820 entry count at `0x6000`, `<= 64`) | Same |
| `+28` (`u32`) | `boot_slot` (`0` = active kernel, `1..3` = snapshot slot) | `boot_drive` (zero-extended BIOS `DL`) |
| `+32` (`u32`) | `boot_flags` (`1`=Verbose, `2`=Safe, `4`=HiContrast, `8`=AutoRollback) | `boot_flags` (`0x01`=Safe, `0x04`=Live, `0x08`=Installer) |
| `+36` (`u32`) | `loaded_sectors` (kernel sector count read from disk) | `iso_magic` (`0x4F534956`, `'VISO'`) |
| `+40` (`u32`) | — | `iso_sector_size` (`512` USB/HDD or `2048` El Torito CD) |
| `+44` (`u32`) | — | `kernel_bytes` |
| `+48` (`u32`) | — | `img_iso_lba` (2048 B ISO LBA of `VIBEOS/VIBEOS.IMG` or `0`) |
| `+52` (`u32`) | — | `img_bytes` (byte length of `VIBEOS/VIBEOS.IMG` or `0`) |

### Extended Memory Map (`>= 1 MiB`)

All ranges are inclusive. Optional arenas are checked against E820 via `memory_usable(lo, hi)` before use.

| Physical Range | Size | Constant / Owner | Purpose |
| --- | ---: | --- | --- |
| `0x00100000`–`0x007FFFFF` | 7 MiB ceiling | `kernel/linker.ld` | Kernel + DOOM `.text`, `.rodata`, build-id, `.data`, `.bss` (`ASSERT(__bss_end < 0x800000)`) |
| `0x00800000`–`0x00FFFFFF` | 8 MiB | `BACKBUFFER_ADDR` | Active desktop software backbuffer (up to `1920×1080×4`) |
| `0x01000000`–`0x017FFFFF` | 8 MiB | `SHADOWBUFFER_ADDR` | Previous desktop frame for 32×32 tile damage comparison |
| `0x01C00000`–`0x01FFFFFF` | 4 MiB (`esp=0x01F00000`) | `stage2.asm` / `paging.c` | Kernel stack (`28–32 MiB`, mapped supervisor NX during Ring-3) |
| `0x02000000`–`0x05FFFFFF` | 64 MiB | `DOOM_HEAP_START` | Embedded DOOM zone heap (`doom_memory_ready`) |
| `0x06000000`–`0x063FFFFF` | 4 MiB | `picture.c` `SURFACE_START` | Two 2 MiB BGRA decoded image preview surfaces |
| `0x06400000`–`0x067FFFFF` | 4 MiB | `picture.c` `SCRATCH_START` | Shared Wuffs PNG/JPEG/gzip/zlib/deflate decoder scratch |
| `0x06800000`–`0x06FFFFFF` | 8 MiB | `WALLPAPER_BASE` | Cached decoded `.vwp` / procedural desktop wallpaper (`wallpaper.inc`) |
| `0x07000000`–`0x077FFFFF` | 8 MiB | `GPU_STAGING` | Pinned VirGL 9-layer window texture staging buffer (`gpu/desktop.inc`) |
| `0x07800000`–`0x078FFFFF` | 1 MiB | Reader font cache | Browser & Help `/share/fonts/reader.vf` glyph mask cache |
| `0x07900000`–`0x079FFFFF` | 1 MiB | Browser layout (in) | Incoming LibWeb `VBL1` display list |
| `0x07A00000`–`0x07AFFFFF` | 1 MiB | Browser layout (live) | Displayed browser layout & text payloads |
| `0x07B00000`–`0x07BFFFFF` | 1 MiB | Browser paint buffer | Decoded browser paint commands (max 14,000) |
| `0x07C00000`–`0x07DFFFFF` | 2 MiB | `CANVAS_PAGE(0..1)` | Double-buffered Terminal 640×360 canvas (1 MiB per page, `canvas.inc`) |
| `0x07E00000`–`0x07E0FFFF` | 64 KiB | `LAUNCH_BASE` | `/dev/launch` staging image published by `vibe run` (`process.inc`) |
| `0x08000000`–`0x081FFFFF` | 2 MiB | `X64_ARENA` (Slot 0) | Slot 0 long-mode PML4, PDPT, PD, and 4 KiB user page tables |
| `0x08200000`–`0x0BFFFFFF` | 62 MiB | `X64_BASE..X64_END` | Slot 0 (Terminal) ELF64 user arena |
| `0x0C000000`–`0x0CFFFFFF` | 16 MiB | `NATIVE_STAGING` | Shared ELF64 file staging buffer (`NATIVE_MAX_IMAGE = 16 MiB`) |
| `0x0D000000`–`0x0D1FFFFF` | 2 MiB | `X64_ARENA + 0x05000000` | Slot 1 (Browser LibWeb) page tables (requires `>= 512 MiB` guest RAM) |
| `0x0D200000`–`0x10FFFFFF` | 62 MiB | Slot 1 user arena | Slot 1 physical RAM (mapped to identical virtual `0x08200000..0x0BFFFFFF`) |
| `0x11000000`–`0x11FFFFFF` | 16 MiB | Browser resource cache | Active web-page CSS/JS/image cache (uses `0x0D000000..0x0DFFFFFF` on 256 MiB guests) |
| BIOS LFB (`BOOTINFO+4`) | Device VRAM | VBE / SVGA / VirtIO | Hardware linear framebuffer |

### ELF64 Virtual Address Layout (Identical in Both Slots)

Enforced by [`user/user.ld`](../user/user.ld), [`kernel/x64/elf.h`](../kernel/x64/elf.h), and [`kernel/x64/paging.c`](../kernel/x64/paging.c):

- `0x08200000`+: `PT_LOAD` code + `.rodata` + `.init_array` mapped **R+X** (`X64_READ | X64_EXEC`, never writable).
- Next 4 KiB page boundary: `PT_LOAD` `.data` + `.bss` mapped **R+W+NX** (`X64_READ | X64_WRITE`).
- `image.brk` .. `0x0BEFEFFF`: Bump heap grown page-by-page via `VIBE_ALLOC` (zeroed **R+W+NX**; reclaimed at exit).
- `0x0BEFF000`–`0x0BEFFFFF`: Unmapped 4 KiB **stack guard page** (`ELF64_HEAP_END = 0x0BEFF000`).
- `0x0BF00000`–`0x0BFFFFFF`: 1 MiB **R+W+NX** user stack (`ELF64_STACK_BASE = 0x0BF00000`; SVR4 `argc`/`argv` pushed at top, `ELF64_MAX_ARGS = 32`, `ELF64_ARG_BYTES = 4096`).
- W^X is strictly enforced: `x64_map()` rejects `X64_WRITE | X64_EXEC` and rejects overlapping remaps.

---

## 2. Complete Ring-3 ELF64 Syscall ABI (`int $0x80`)

Defined in [`kernel/x64/abi.h`](../kernel/x64/abi.h), validated in [`kernel/x64/syscall.c`](../kernel/x64/syscall.c), serviced by [`kernel/x64/services.inc`](../kernel/x64/services.inc), and wrapped in [`user/vibe.h`](../user/vibe.h).

**Register convention**: Call number in `RAX`; arguments 1–4 in `RDI`, `RSI`, `RDX`, `RCX`. Return value in `RAX` (`>= 0` on success, negative `-VIBE_E*` on failure).

### Error Codes (`kernel/x64/abi.h`)

| Constant | Value | Meaning |
| --- | ---: | --- |
| `VIBE_ENOENT` | `2` | File or virtual `/proc` path does not exist |
| `VIBE_EIO` | `5` | Disk/ATA read/write error or audio synth error |
| `VIBE_EBADF` | `9` | Invalid file descriptor (`VIBE_WRITE` accepts only `fd 1` or `2`) |
| `VIBE_ENOMEM` | `12` | Out of heap space (`ELF64_HEAP_END`) or unavailable canvas physical RAM |
| `VIBE_EACCES` | `13` | `VIBE_SAVE_FILE` target is outside `/home/user` or forbidden |
| `VIBE_EFAULT` | `14` | Unmapped/inaccessible user pointer or page permission mismatch |
| `VIBE_EEXIST` | `17` | `VIBE_SAVE_FILE` target already exists (overwrite refused) |
| `VIBE_EISDIR` | `21` | Attempted to read a VibeFS directory as a file |
| `VIBE_EINVAL` | `22` | Invalid opcode, range, count (`> VIBE_IO_MAX`), non-ASCII text, or canvas not open |
| `VIBE_ENOSPC` | `28` | Destination buffer smaller than file size, VibeFS 64-node table full, or `> 512` vector draws/frame |
| `VIBE_ENAMETOOLONG` | `36` | Path exceeds `VIBE_PATH_MAX` (`256` incl. NUL) or text exceeds `VIBE_CANVAS_TEXT_MAX` (`80`) |
| `VIBE_ENOSYS` | `38` | Unknown syscall or service omitted from task's `X64Services` table (e.g., Browser worker) |

### Core Syscalls (`0..10`)

| `#` | Name | Arguments (`RDI, RSI, RDX, RCX`) | Behavior & Exact Bounds |
| ---: | --- | --- | --- |
| `0` | `VIBE_EXIT` | `(status)` | Terminates process; low 32 bits of `status` reported as `ELF64: exit N`. |
| `1` | `VIBE_WRITE` | `(fd, src, length)` | `fd` must be `1` or `2`; `length <= VIBE_IO_MAX` (`65536`). Queues bytes to Terminal (`x64_output`). |
| `2` | `VIBE_READ_FILE` | `(path, dst, capacity)` | Reads entire file from VibeFS -> AppFS -> `/proc/*`. Fails with `-VIBE_ENOSPC` if `capacity < size`. `capacity <= 65536`. |
| `3` | `VIBE_CLOCK_MS` | `()` | Returns unsigned 32-bit monotonic uptime in ms (wraps every `2^32` ms). |
| `4` | `VIBE_SAVE_FILE` | `(path, src, length)` | Creates a **new** file under `/home/user` (`length <= 65536`). Refuses overwrite (`-VIBE_EEXIST`) and non-home paths (`-VIBE_EACCES`). (`vibe run` compiler gets special one-shot `/dev/launch` publish hook.) |
| `5` | `VIBE_ALLOC` | `(bytes)` | Maps zeroed 4 KiB-aligned RW+NX pages from `heap_next` up to `ELF64_HEAP_END`; returns virtual address or negative error. Reclaimed on exit. |
| `6` | `VIBE_PREAD_FILE` | `(path, dst, capacity, offset)` | Reads up to `capacity` (`<= 65536`) bytes starting at `offset` (`<= 0xFFFFFFFF`). Returns `0` at/past EOF; use for files `> 64 KiB` (e.g., AppFS assets). |
| `7` | `VIBE_FILE_SIZE` | `(path)` | Returns file byte length (VibeFS -> AppFS -> `/proc/*`) or `-VIBE_ENOENT`/`-VIBE_EISDIR`. |
| `8` | `VIBE_SLEEP` | `(milliseconds)` | Suspends calling task (`ms <= VIBE_SLEEP_MAX_MS = 10000`). `0` yields remainder of slice. |
| `9` | `VIBE_CANVAS` | `(op, a, b, c)` | 640×360 canvas drawing, input, VibeUI widgets (`10..17`), and pixel blit (`18`). Terminal slot only. |
| `10` | `VIBE_AUDIO` | `(op, a, b, c)` | Multi-track 6-bus audio mixer, 4-voice synth, and Ring-3 streaming PCM ring (`0..7`). Terminal slot only. |

### `VIBE_CANVAS` Opcodes (`0..18`, Syscall `9`)

| `op` | Macro | Arguments (`RSI, RDX, RCX`) | Behavior & Return |
| ---: | --- | --- | --- |
| `0` | `VIBE_CANVAS_OPEN` | — | Allocates/activates double-buffered 640×360 canvas (`0x07C00000..0x07DFFFFF`). Fails `-VIBE_EINVAL` if already open. |
| `1` | `VIBE_CANVAS_COLOR` | `(rgb)` | Sets active `0x00RRGGBB` color (`<= 0xFFFFFF`). |
| `2` | `VIBE_CANVAS_RECT` | `(x, y, w \| (h<<16))` | Filled clipped rectangle. Counts toward 512 vector-op/frame cap. |
| `3` | `VIBE_CANVAS_CIRCLE` | `(x, y, radius)` | Filled clipped circle. Counts toward 512 vector-op/frame cap. |
| `4` | `VIBE_CANVAS_TEXT` | `(x, y, ascii_ptr)` | Draws 8×12 antialiased ASCII (`<= 80` printable chars). Counts toward 512 vector-op/frame cap. |
| `5` | `VIBE_CANVAS_SHOW` | — | Swaps canvas pages, marks Terminal dirty, resets vector draw counter, clears next back page. |
| `6` | `VIBE_CANVAS_KEY` | — | Pops next queued ASCII key (32-byte ring) or `0`. (`Esc` and `Ctrl+C` set `canvas.stop = 1` and cancel the app.) |
| `7` | `VIBE_CANVAS_CLICK` | — | Pops next queued click (16-entry ring) into `last`; returns `1` if a click was consumed, else `0`. |
| `8` | `VIBE_CANVAS_MOUSE_X` | — | Returns `x` (`0..639`) of last consumed click. |
| `9` | `VIBE_CANVAS_MOUSE_Y` | — | Returns `y` (`0..359`) of last consumed click. |
| `10` | `VIBE_UI_BEGIN` | `(0, 0, title)` | Begins immediate-mode native VibeUI frame in `kernel/ui/native.inc`. |
| `11` | `VIBE_UI_LABEL` | `(0, 0, label)` | Draws bounded ASCII label (`<= 80` chars). |
| `12` | `VIBE_UI_BUTTON` | `(0, 0, label)` | Draws button; returns `1` when activated by click or keyboard, else `0`. |
| `13` | `VIBE_UI_CHECK` | `(checked, 0, label)` | Draws checkbox; returns updated `0`/`1` state. |
| `14` | `VIBE_UI_SLIDER` | `(value, 0, label)` | Draws slider; returns updated value in `0..100`. |
| `15` | `VIBE_UI_PROGRESS` | `(value, 0, 0)` | Draws progress bar (`0..100`). |
| `16` | `VIBE_UI_ROW` | `(columns, 0, 0)` | Starts multi-column VibeUI layout row. |
| `17` | `VIBE_UI_END` | — | Finishes and presents VibeUI frame. |
| `18` | `VIBE_CANVAS_BLIT` | `(x\|(y<<16), w\|(h<<16), rgb_ptr)` | Copies `w×h` packed `u32` `0x00RRGGBB` pixels directly to active canvas page. Requires `w,h >= 1`, `x+w <= 640`, `y+h <= 360`. **Bypasses the 512 vector-op cap.** |

### `VIBE_AUDIO` Opcodes (`0..7`, Syscall `10`)

Bus IDs: `0` = `Music Player`, `1` = `DOOM SFX`, `2` = `DOOM Music`, `3` = `System Alerts`, `4` = `Studio Synth`, `5` = `Native Apps`.
Synth waveforms: `0` = Sine, `1` = Square, `2` = Saw, `3` = Chime.

| `op` | Macro | Arguments (`RSI, RDX, RCX`) | Return / Bounds |
| ---: | --- | --- | --- |
| `0` | `VIBE_AUDIO_INFO` | — | `avail \| (muted<<1) \| (vol<<8) \| (active_tracks<<16)` |
| `1` | `VIBE_AUDIO_MASTER` | `(vol 0..100, muted 0..1)` | Sets master volume and mute (`0` on success). |
| `2` | `VIBE_AUDIO_BUS_GET` | `(bus 0..5)` | `vol \| (muted<<8) \| (solo<<9) \| ((pan+100)<<16)` |
| `3` | `VIBE_AUDIO_BUS_SET` | `(bus 0..5, vol\|(muted<<8)\|(solo<<9), pan+100)` | `vol <= 100`, `pan+100` in `0..200` (`pan -100..+100`). |
| `4` | `VIBE_AUDIO_BUS_PEAK` | `(bus 0..5 or 255=master)` | `peak_l \| (peak_r<<8)` (`0..255` each). |
| `5` | `VIBE_AUDIO_SYNTH` | `(voice\|(bus<<8)\|(wave<<16), freq\|(vol<<16), ms)` | `voice 0..3`, `bus 0..5`, `wave 0..3`, `freq 0` or `20..20000` Hz, `vol 0..100`, `ms 0..5000`. (`freq==0` or `ms==0` stops `voice`.) |
| `6` | `VIBE_AUDIO_PCM_PUSH` | `(ptr_s16, frames, rate\|(stereo<<24))` | Streams signed 16-bit PCM into Bus 5 (`Native Apps`) ring (4,096 frames). `frames 1..4096`, `rate 4000..96000` Hz. Returns frames queued. |
| `7` | `VIBE_AUDIO_STOP` | `(scope 0..3)` | `0`=all, `1`=WAV tracks, `2`=synth voices, `3`=native PCM ring. |

### Execution Budgets (`kernel/x64/process.inc`)

- Each non-interactive task gets `NATIVE_TICKS = 2000` timer ticks, `100,000` syscalls, and `10,000 ms` active wall time (sleep time excluded).
- Interactive canvas apps (`canvas.visible == 1`) receive an automatic budget refill every `10,000 ms`, allowing indefinite interactive sessions as long as they sleep cooperatively (e.g., `vibe_sleep(16)`).

---

## 3. Virtual `/proc/*` Files

Lookup priority in `x64_read_file()` ([`kernel/x64/services.inc`](../kernel/x64/services.inc)) is strictly **VibeFS -> AppFS -> `/proc/*`**. Virtual `/proc/*` paths are read-only and visible only to Terminal ELF64 programs (and `cat` where wired); the Browser HTML worker (`/bin/lady`) uses an isolated `libweb_read` callback exposing only `/dev/page`, `/dev/base`, `/dev/view`, and `/dev/res/NN` and **never** sees `/proc/*`.

| Virtual Path | Producer / Formatter | Contents & Key Fields |
| --- | --- | --- |
| `/proc/sysinfo` | `x64_proc_generate` ([`services.inc`](../kernel/x64/services.inc)) | `os`, `uptime_ms`, `fs_used_nodes`, `fs_max_nodes`, `fs_files`, `fs_bytes`, `appfs_count`, `memory_mib`, `screen`, `refresh_hz`, `frames`, `frame_ms`, `gpu` (`virgl`/`vga`), `audio_vol`, `audio_muted`, `rtc_date`, `rtc_time`. |
| `/proc/files` | `x64_proc_generate` ([`services.inc`](../kernel/x64/services.inc)) | One line per mounted VibeFS node: `D 0 /path` or `F <bytes> /path`. |
| `/proc/apps` | `x64_proc_generate` ([`services.inc`](../kernel/x64/services.inc)) | Up to 128 AppFS entries: `<bytes> <path>` (e.g. `/bin/artcraft`, `/share/wallpapers/glacier.vwp`). |
| `/proc/windows` | `x64_proc_generate` ([`services.inc`](../kernel/x64/services.inc)) | Active window slots: `<slot> desk=<1|2> <open|min> <title>`. |
| `/proc/events` | `x64_proc_generate` ([`services.inc`](../kernel/x64/services.inc)) | Recent notification history: `<sec>s [<title>] <body>`. |
| `/proc/klog` | `klog_format_proc` ([`telemetry.inc`](../kernel/telemetry.inc)) | Structured kernel ring log (up to 96 entries) with seq, timestamp ms, severity (`TRACE..ERROR`), and 11 tags (`BOOT`, `WM`, `FS`, `NET`, `SSH`, `AUDIO`, `GPU`, `X64`, `UI`, `THEME`, `SEC`). |
| `/proc/telemetry` | `telem_format_proc` ([`telemetry.inc`](../kernel/telemetry.inc)) | Live `key=value` counters across Frame/GPU, ELF64/Syscalls/Blits/UI, Storage/FS, Net/HTTP/SSH, Audio/Mixer, UI/Themes/Events, and Warn/Error totals. |
| `/proc/mixer` | `mixer_proc_format` ([`mixer.inc`](../kernel/mixer.inc)) | Audio driver availability, master vol/mute/peak L/R, active sources, synth count, native ring queued frames, per-bus `vol`/`muted`/`solo`/`pan`/`peak_l`/`peak_r`/`active` (`0..5`), and track `0..3` state. |
| `/proc/snapshots` | Snapshot subsystem / `vibeupdate` | Booted slot (`0..3`), pending update status, boot attempts, rollback target, and status/CRC/sectors for snapshot slots `1..3` at `LBA 147456+`. |
| `/proc/vpkg` | `vpkg_proc_format` ([`vpkg.inc`](../kernel/vpkg.inc)) | `version=VPKGDB01`, `status`, `db_lba=168000`, `data_lba=168008`, `data_sectors=20408`, `used_sectors`, `installed`, `capacity=16`, `base_bin`, `generation`, plus one `pkg=...` record per installed package. |
| `/proc/disks` | `installer_proc_format` ([`installer.inc`](../kernel/installer.inc)) | Live ISO vs HDD boot mode, boot flags, and all 4 legacy IDE channels (`pri_master`, `pri_slave`, `sec_master`, `sec_slave`) with ATA/ATAPI type, size MiB, writable flag, VibeFS/AppFS/VBKSPAN1 detection, and model string. |

---

## 4. All `/etc/*` Configuration & State Files

Every `/etc/*` file lives inside the signed-in account's isolated VibeFS2 volume and **consumes one of that account's 63 usable nodes** (`FS_MAX_NODES = 64` including `/`).

| Path | Owner Module | Format & Purpose |
| --- | --- | --- |
| `/etc/settings.conf` | [`kernel/kernel.c`](../kernel/kernel.c) | Seeded text key/value (`accent=...`, `wallpaper=...`). |
| `/etc/desktop.prefs` | [`kernel/session.inc`](../kernel/session.inc) | Binary desktop preferences record (accent, wallpaper, shadows, edge snap, display mode). |
| `/etc/theme.cfg` | [`kernel/themes.inc`](../kernel/themes.inc) | Active theme slug (`0..9`), wallpaper mode (`image`/`gradient`/`solid`/`grid`/`folds`), custom wallpaper path, and system font (`0..5`). |
| `/etc/a11y.cfg` | [`kernel/a11y.inc`](../kernel/a11y.inc) | 12-byte versioned binary record (`VA11`, ver `1`, 7 boolean flags: contrast, cursor, bold, sticky, motion, bell, loupe). |
| `/etc/notify.cfg` | [`kernel/notify.inc`](../kernel/notify.inc) | Notification center Do-Not-Disturb & banner preferences. |
| `/etc/refresh.cfg` | [`kernel/pacing.inc`](../kernel/pacing.inc) | Desktop target frame rate (`60` or `120` Hz). |
| `/etc/audio.cfg` | [`kernel/kernel.c`](../kernel/kernel.c), [`kernel/mixer.inc`](../kernel/mixer.inc) | 3-byte binary record (`ver=1`, `master_vol 0..100`, `muted 0..1`). |
| `/etc/mixer.cfg` | [`kernel/mixer.inc`](../kernel/mixer.inc) | 32-byte checksummed record (`VMIX`, ver `1`, 6 buses × `{vol, muted, solo, pan+100}`, 16-bit checksum). |
| `/etc/network.conf` | [`kernel/net/preferences.inc`](../kernel/net/preferences.inc) | Manual or DHCP IPv4 settings (`ip`, `netmask`, `gateway`, `dns`). |
| `/etc/ssh_host_ecdsa_key` | [`kernel/sshd.inc`](../kernel/sshd.inc) | 36-byte persisted NIST P-256 host key (`VSH1` + 32-byte big-endian private scalar). |
| `/etc/web.bookmarks` | [`kernel/net/chrome.inc`](../kernel/net/chrome.inc) | Fixed-stride array of saved browser URLs (migrates legacy `/etc/web.favorite` if absent). |
| `/etc/web.zoom` | [`kernel/net/browser.inc`](../kernel/net/browser.inc) | 1-byte browser text zoom level (`'1'` or `'2'`). |
| `/etc/browser.session` | [`kernel/net/browser.inc`](../kernel/net/browser.inc) | Saved open browser tab URLs restored on launch. |
| `/etc/calendar.txt` | [`kernel/app_calendar.inc`](../kernel/app_calendar.inc) | Saved Studio Calendar notes/events. |
| `/etc/fs-manifest.txt` | [`kernel/storage_check.inc`](../kernel/storage_check.inc) | Sorted `<crc32> <bytes> <path>` file integrity manifest written by `fsmanifest save` and verified by `fsmanifest verify`. |
| `/etc/last-job-fault.txt` | [`kernel/jobs.inc`](../kernel/jobs.inc) | Post-mortem diagnostic written when the 32-bit Ring-3 document job faults (`jobcheck fault`/`bounds`). |

---

## 5. Fragile Test Contracts Agents Must Preserve

### A. `tests/test_shell.py` Raw Source Slicing (`#if !__STDC_HOSTED__`)

[`tests/test_shell.py`](../tests/test_shell.py) does **not** compile all of `kernel/kernel.c`. Instead, it cuts **7 exact character ranges** out of `kernel/kernel.c`, concatenates them with RAM-backed ATA stubs, `kernel/player.inc`, `kernel/pacing.inc`, `kernel/x64/services.inc`, and `kernel/codex.inc`, and compiles the result with host `gcc` (`__STDC_HOSTED__ == 1`) under AddressSanitizer and UBSan:

1. `typedef unsigned char u8;` .. `static inline void outb(`
2. `static void k_memset(` .. `static void serial_init(`
3. `static int fs_flush_dir(` .. `static void editor_load_node(`
4. `static void editor_load_node(` .. `static u8 glyph_row(`
5. `static void term_clear(` .. `static int point_in_rect(`
6. `static void print_prompted_command(` .. `static void handle_menu_key(`
7. `static void editor_move_vertical(` .. `static void settings_activate(`

**Rules for agents editing inside or near these slices:**
- Never rename or reorder those anchor function signatures without updating `tests/test_shell.py`.
- Any `.inc` file included inside those slices (or symbols called from them) MUST compile under host 64-bit `gcc` when `__STDC_HOSTED__ == 1`. Guard framebuffer, window-manager, VirGL, RTC, and hardware-port globals with `#if !__STDC_HOSTED__`.
- Always run `python3 tests/test_shell.py` after touching `kernel/kernel.c`, `storage_check.inc`, `shell_extra.inc`, `services.inc`, `codex.inc`, `player.inc`, or `pacing.inc`.

### B. Settings & System Keyboard Wrap-Navigation (`test-session.py`, `test-jobs.py`)

- **Settings General tab** ([`kernel/kernel.c`](../kernel/kernel.c), `WM_SETTINGS_COUNT == 12`, rows `0..11`): [`scripts/test-session.py`](../scripts/test-session.py) runs `settings`, sends `Up` (which wraps `0 -> WM_SETTINGS_COUNT - 1 = 11`), sends `Enter`, and asserts `refresh` prints `Desktop target 120 Hz`. **Row `WM_SETTINGS_COUNT - 1` MUST remain `"DESKTOP TARGET"`.** Add new appearance/accessibility/storage controls to Settings sub-tabs (`kernel/settings_extra.inc`) rather than shifting row `11`.
- **System window tabs** ([`kernel/activity.inc`](../kernel/activity.inc), `SYSTEM_PAGES == 6`): Both [`scripts/test-session.py`](../scripts/test-session.py) and [`scripts/test-jobs.py`](../scripts/test-jobs.py) run `system`, send `Left` (wrapping `0 -> SYSTEM_PAGES - 1`), and send `Delete` to cancel a running Ring-3 job. **Tab `0` MUST remain `SYSTEM_PAGE_OVERVIEW` and tab `SYSTEM_PAGES - 1` MUST remain `SYSTEM_PAGE_JOBS`.** Insert any new System tabs between `1` and `SYSTEM_PAGES - 2`.

---

## 6. How to Safely Add a New Native ELF64 App

Adding an application to `user/` costs **0 bytes of kernel code and 0 bytes of kernel BSS**, runs with full W^X memory protection, and gets a 62 MiB private address space.

1. **Create `user/<name>.c` (C11) or `user/<name>.cpp` (C++23):**
   - Include `"vibe_util.h"` (which pulls in `"vibe.h"` and `../kernel/x64/abi.h`). For 640×360 pixel-blitted dark-studio GUI apps, also include `"art_gfx.h"` (see [`docs/ARTCRAFT.md`](ARTCRAFT.md)).
   - Use **zero** host libc or STL headers. Allocate large buffers with `vibe_alloc()` rather than huge stack frames or static arrays.
   - Stream files `> 64 KiB` using `vibe_pread_file()` / `vu_read_all()`.
   - When saving under `/home/user`, remember `vibe_save_file()` refuses to overwrite existing files (`-VIBE_EEXIST`); handle errors gracefully.
   - Support `--help` and `--self-test` (printing `<name>: OK` and returning `0`) for automated QA coverage in [`scripts/test-all-apps.py`](../scripts/test-all-apps.py).
   - For interactive canvas apps, loop with `vibe_sleep(16)` so CPU budgets renew cleanly, and exit cleanly on `q` / `Esc`.
2. **Syntax-check cleanly with zero stray artifacts:**
   ```sh
   gcc -m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -fno-pic \
       -fno-asynchronous-unwind-tables -mno-red-zone -Wall -Wextra -Iuser -std=gnu11 \
       -fsyntax-only user/<name>.c
   ```
   (For C++23 use `g++ ... -std=c++23 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fsyntax-only user/<name>.cpp`.)
3. **Register in [`user/user.mk`](../user/user.mk):** Add `<name>` to `USER_NAMES`.
4. **Verify static ELF64 constraints & guest execution:**
   ```sh
   make -j8 BUILD_DIR=<work-dir> test-native   # Validates W^X segments via tests/test-elf64.c
   make -j8 BUILD_DIR=<work-dir> image
   ```
   Boot in QEMU and verify `run <name> --self-test` prints `<name>: OK` and `ELF64: exit 0`.

---

## 7. How to Safely Add a New Kernel `.inc` Module

Only add kernel-resident `.inc` code for hardware drivers, filesystems, window-manager primitives, `/proc/*` hooks, or shell built-ins that strictly require Ring-0 access.

1. **Freestanding `-m32` discipline:**
   - No libc headers/functions; use VibeOS primitives (`u8`/`u16`/`u32`/`i32`, `k_memset`, `k_memcpy`, `k_strlen`, `str_eq_ci`, `str_copy`, `append_str`, `append_u32`, `platform_ticks_ms()`, `fs_*`, `appfs_*`, `term_print`/`term_println`, `serial_puts`).
   - **Zero 64-bit `/` or `%`** (no `libgcc`).
   - Mark all helpers `static` and eliminate every `-Wall -Wextra` warning.
2. **Enforce strict BSS & binary budgets:**
   - Add a `_Static_assert` pinning your module's static state size (target a few hundred bytes to a few KiB).
   - After linking, inspect `size <work-dir>/kernel.elf` and `stat -c%s <work-dir>/kernel.bin`:
     - `__bss_end` must stay safely below `0x00800000` (8 MiB).
     - `kernel.bin` must stay safely below `6,127 * 512 = 3,137,024` bytes.
3. **Wire carefully in [`kernel/kernel.c`](../kernel/kernel.c):**
   - `Makefile`'s `DESKTOP_HEADERS` automatically tracks `kernel/*.inc`.
   - If your `#include` lands inside a `tests/test_shell.py` slice, guard all GUI/hardware calls with `#if !__STDC_HOSTED__`.
   - Never break `MAX_WINDOWS == 8`, Settings General row `11`, or System tab `0` / last tab.
4. **Write a host unit test + QEMU check:**
   - Follow [`tests/test-telemetry.c`](../tests/test-telemetry.c) or [`tests/test-vpkg.c`](../tests/test-vpkg.c) to unit-test your `.inc` file under host `gcc -fsanitize=address,undefined` before booting QEMU.
   - Run `make BUILD_DIR=<work-dir> test-unit` and relevant QEMU suites before finishing.
