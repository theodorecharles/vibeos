# VibeOS Agent Instructions (`CLAUDE.md`)

Read [`AGENTS.md`](AGENTS.md) first — it is the authoritative root contract for VibeOS. This file provides the fast-reference invariants, commands, and doc pointers auto-loaded by Claude Code and companion LLM agents.

## Core Architecture

- **Kernel (`kernel/`)**: Freestanding 32-bit i386 C99 + NASM (`-m32 -std=gnu99 -ffreestanding -fno-builtin -mno-sse -mno-sse2 -mno-mmx -Wall -Wextra -O2`, `-nostdlib`, **no `libgcc`**, **no libc**).
- **Userland (`user/`)**: Static Ring-3 x86-64 ELF64 (`-m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone`, C11 / C++23 `-fno-exceptions -fno-rtti`, **no host libc/STL**), using `int $0x80` syscalls `0..10` defined in [`kernel/x64/abi.h`](kernel/x64/abi.h) and wrapped in [`user/vibe.h`](user/vibe.h) / [`user/vibe_util.h`](user/vibe_util.h).
- **Not Linux / Not POSIX**: No `fork`, `exec`, `pthread`, POSIX sockets, or host shared libraries exist in the guest.

## Non-Negotiable Invariants

| Invariant | Exact Limit / Rule | Enforced By |
| --- | --- | --- |
| Disk safety | Never run `make clean` on user disks; isolate work with `BUILD_DIR=<work-dir>` | [`scripts/disk_access.py`](scripts/disk_access.py) |
| Kernel BSS ceiling | `__bss_end < 0x00800000` (8 MiB; backbuffer starts at `0x800000`) | [`kernel/linker.ld`](kernel/linker.ld) |
| Kernel disk size | `kernel.bin <= 6,127 * 512` B (LBA `16..2047` + `4096..8190`) | [`kernel/linker.ld`](kernel/linker.ld), [`boot/stage2.asm`](boot/stage2.asm) |
| Stage 2 size & trailer | `stage2.bin <= 4,096` B ending with 24-byte `VBKSPAN1` record | [`scripts/build-image.py`](scripts/build-image.py) |
| No 64-bit `/` or `%` | Zero 64-bit div/mod in `-m32` kernel code (no `__udivdi3`/`__divdi3`) | `-nostdlib` link |
| Compositor layers | `MAX_WINDOWS == 8` and `GPU_LAYER_COUNT == 9` | [`kernel/ui/clients.inc`](kernel/ui/clients.inc), [`kernel/gpu/scanout.h`](kernel/gpu/scanout.h) |
| Storage & I/O caps | `FS_MAX_NODES = 64`, `FS_FILE_MAX = 65536`, `VIBE_IO_MAX = 65536`, `help.vhb <= 256 KiB` | [`kernel/kernel.c`](kernel/kernel.c), [`scripts/build-help.py`](scripts/build-help.py) |
| `vibe_save_file` policy | Creates **new** files under `/home/user` only (`-VIBE_EEXIST` / `-VIBE_EACCES`) | [`kernel/x64/services.inc`](kernel/x64/services.inc) |
| Host test slicing | Keep [`tests/test_shell.py`](tests/test_shell.py) anchor functions intact; guard HW code with `#if !__STDC_HOSTED__` | [`tests/test_shell.py`](tests/test_shell.py) |
| UI wrap-navigation | Settings General last row = `"DESKTOP TARGET"`; System tab `0` = Overview, last tab = Jobs | [`scripts/test-session.py`](scripts/test-session.py), [`scripts/test-jobs.py`](scripts/test-jobs.py) |

## Fast-Reference Commands

```sh
# Syntax-check a single userland ELF64 file with zero artifacts
gcc -m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -fno-pic \
    -fno-asynchronous-unwind-tables -mno-red-zone -Wall -Wextra -Iuser -std=gnu11 \
    -fsyntax-only user/<app>.c

g++ -m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -fno-pic \
    -fno-asynchronous-unwind-tables -mno-red-zone -Wall -Wextra -Iuser -std=c++23 \
    -fno-exceptions -fno-rtti -fno-threadsafe-statics -fsyntax-only user/<app>.cpp

# Build & run host tests in an isolated BUILD_DIR
make -j8 BUILD_DIR=<work-dir> image
make BUILD_DIR=<work-dir> test-unit
make BUILD_DIR=<work-dir> test-native

# Check kernel binary & BSS headroom
size <work-dir>/kernel.elf
stat -c%s <work-dir>/kernel.bin     # Must be <= 3,137,024 bytes (6,127 sectors)
```

## Fast-Reference Guest Diagnostics (Inside VibeOS Terminal / SSH)

| Subsystem | Commands & `/proc` Feeds |
| --- | --- |
| Kernel / Memory / Logs | `debug status`, `debug mem`, `debug windows`, `debug heap`, `log tag <TAG>`, `telemetry`, `cat /proc/klog`, `cat /proc/telemetry`, `run vibedebug` |
| Storage & Integrity | `df`, `diskinfo`, `fsck`, `fsck repair`, `crc32 <file>`, `fsmanifest verify`, `appfsck`, `cat /proc/files`, `cat /proc/apps` |
| Audio Mixer | `mixer status`, `mixer chord`, `mixer solo <bus> off`, `mixer reset`, `cat /proc/mixer`, `run vibemixer` |
| SSH-2 & Network | `net`, `sshd status`, `sshd start`, `sshd keygen`, `debug trace ssh on` |
| Themes, Fonts, A11y | `theme list`, `wallpaper status`, `font list`, `a11y status`, `a11y reset`, `run vibethemes` |
| Packages & Snapshots | `vpkg list`, `vpkg verify`, `cat /proc/vpkg`, `snapshot list`, `snapshot verify`, `sysupdate status`, `cat /proc/snapshots`, `run vibeupdate` |
| Disk Installer | `install scan`, `install status`, `cat /proc/disks` |

## Documentation Index

- [`AGENTS.md`](AGENTS.md) — Root subsystem map, build/test matrix, and safety guardrails.
- [`docs/AGENT-HANDBOOK.md`](docs/AGENT-HANDBOOK.md) — Physical memory map, full syscall ABI, `/proc/*` & `/etc/*` catalogs, and recipes for adding ELF64 apps & kernel `.inc` modules.
- [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md) — Symptom -> diagnosis -> fix playbooks.
- [`docs/RUNBOOK.md`](docs/RUNBOOK.md) — Unstarted future roadmap backlog, release/ISO build procedures, USB flashing, snapshot rollback, and full QA matrix.
- [`docs/DISK-LAYOUT.md`](docs/DISK-LAYOUT.md) — Sector-by-sector LBA map of `vibeos.img` and `vibeos-installer.iso`.
- [`docs/UI.md`](docs/UI.md), [`docs/ARTCRAFT.md`](docs/ARTCRAFT.md), [`docs/SYSTEM-FEATURES.md`](docs/SYSTEM-FEATURES.md), [`docs/VIBE.md`](docs/VIBE.md), [`docs/CODEX-BRIDGE.md`](docs/CODEX-BRIDGE.md).
