# VibeOS AI Agent Guide (`AGENTS.md`)

This is the root engineering contract for Codex and all AI coding agents working on **VibeOS** — whether editing the repository on a Linux host or assisting from inside VibeOS via the [Codex COM2 serial bridge](docs/CODEX-BRIDGE.md).

## What VibeOS Is

VibeOS is a **100% independent bare-metal x86 operating system** with no Linux kernel, no glibc, no musl, and no POSIX `fork`/`exec`/socket layer:

- **32-bit i386 freestanding kernel** (`kernel/`): Compiled with `-m32 -std=gnu99 -ffreestanding -fno-builtin -mno-sse -mno-sse2 -mno-mmx -Wall -Wextra -O2` and linked `-nostdlib` with **no `libgcc`**. Owns boot handoff, BIOS/VBE + VirtIO-GPU/VirGL 3D + VMware SVGA II 2D graphics, PS/2 & VMware absolute mouse, ATA PIO storage, VibeFS2, AppFS, local accounts, cooperative window manager & VibeUI desktop, Intel HD Audio 48 kHz multi-track mixer, PCI E1000 + lwIP + BearSSL + SSH-2 server (`sshd`), structured logging/telemetry, package manager (`vpkg`), installer, and an embedded DOOM engine (`kernel/doom/`).
- **64-bit x86-64 static Ring-3 ELF64 userland** (`user/`): Compiled with `-m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone` (C11 / C++23 `-fno-exceptions -fno-rtti`) and linked statically to `user/user.ld` with `user/start.S`. Runs in isolated long-mode 4 KiB page tables with W^X enforcement, entering the kernel exclusively via `int $0x80` ([`kernel/x64/abi.h`](kernel/x64/abi.h)). Packaged read-only under `/bin` on AppFS with **0 bytes of additional kernel RAM**.
- **Optional Ladybird HTML worker** (`ports/ladybird/`): Freestanding Rust + C++23 port of Ladybird's LibWeb HTML/CSS parser, LibURL, and LibJS running as an isolated `/bin/lady` Ring-3 ELF64 process.

## Golden Rules & Safety Guardrails

1. **NEVER run `make clean` on a directory containing user disks.** `make clean` runs `rm -rf $(BUILD_DIR)` and permanently destroys `vibeos.img`, accounts, VibeFS documents, installed `.vpkg` packages, snapshots, and DOOM saves. Ordinary `make image` rebuilds update only the bootloaders, kernel, and AppFS atomically while preserving user data.
2. **ALWAYS isolate experiments with a separate `BUILD_DIR`.** Pass `BUILD_DIR=<work-dir>` (for example an untracked scratch subdir under `BUILD_DIR=build/<work>`) so you never touch a live or user-owned disk. Always shut down running VMs cleanly before rebuilding disks (`scripts/disk_access.py` refuses writes while a VM holds the disk).
3. **NEVER commit build outputs, disks, IWADs, or secrets.** `/build/` is gitignored; `assets/.gitignore` ignores `*.wad`, `*.zip`, and `FREEDOOM-*.txt`. Never stage `.img`, `.vmdk`, `.vmx`, `.iso`, host keys, or credentials.
4. **Preserve hard kernel geometry and memory invariants:**
   - `MAX_WINDOWS == 8` and `GPU_LAYER_COUNT == 9` (8 window layers + 1 overlay layer; enforced by `_Static_assert` in [`kernel/ui/clients.inc`](kernel/ui/clients.inc) and [`kernel/gpu/scanout.h`](kernel/gpu/scanout.h)).
   - Kernel `__bss_end < 0x00800000` (8 MiB ceiling; enforced by [`kernel/linker.ld`](kernel/linker.ld) because the desktop backbuffer starts at `0x00800000`). Put large GUI/studio apps in Ring-3 ELF64 `user/` (`vibe_alloc()`) instead of kernel BSS.
   - Loadable `kernel.bin <= 6,127 * 512` bytes (`3,137,024` B) across two disk extents: LBA `16..2047` (2,032 sectors) + LBA `4096..8190` (4,095 sectors), enforced by [`kernel/linker.ld`](kernel/linker.ld), [`boot/stage2.asm`](boot/stage2.asm), and [`scripts/build-image.py`](scripts/build-image.py).
   - `stage2.bin <= 4,096` bytes (8 sectors) ending with the 24-byte `VBKSPAN1` trailer `(count, 2032, 4096, 8191)`.
5. **ZERO 64-bit integer division or modulo in 32-bit kernel code.** Because the kernel links with `-nostdlib` and no `libgcc`, any 64-bit `/` or `%` emits undefined `__udivdi3`/`__divdi3`/`__umoddi3`/`__moddi3` references. Always use 32-bit `u32`/`i32` arithmetic or a shift-subtract helper.
6. **ZERO host libc or STL headers/calls** in `kernel/` or `user/`. (`kernel/doom/include/` is DOOM's private freestanding shim — do not include it from general OS code.)
7. **Respect storage, Help, and syscall caps:**
   - Compiled Help book `/share/help.vhb <= 256 KiB`, max 64 chapters, 8,192 blocks, 16,384 spans, 64 KiB per chapter ([`scripts/build-help.py`](scripts/build-help.py)).
   - `VIBE_IO_MAX = 65536` (64 KiB per syscall), `VIBE_PATH_MAX = 256`, `FS_MAX_NODES = 64` (root + 63 files/dirs per account, including `/etc/*` configs), `FS_FILE_MAX = 65536` (64 KiB max VibeFS file), `FS_NAME_MAX = 27`.
   - `vibe_save_file` only creates **new** files inside `/home/user` (fails with `-VIBE_EEXIST` if the file exists and `-VIBE_EACCES` outside `/home/user`).
8. **Preserve fragile test contracts:**
   - [`tests/test_shell.py`](tests/test_shell.py) slices exact function ranges directly out of [`kernel/kernel.c`](kernel/kernel.c) and compiles them with host `gcc` (`__STDC_HOSTED__ == 1`) + ASan/UBSan. Guard kernel-only hardware/graphics references inside sliced files with `#if !__STDC_HOSTED__` and do not rename anchor signatures.
   - [`scripts/test-session.py`](scripts/test-session.py) opens Settings and presses `Up` to wrap to row `11` (`"DESKTOP TARGET"`); keep `"DESKTOP TARGET"` as the last General Settings row (`WM_SETTINGS_COUNT - 1`).
   - [`scripts/test-session.py`](scripts/test-session.py) and [`scripts/test-jobs.py`](scripts/test-jobs.py) open System and press `Left` to wrap from Overview (`0`) to Jobs (`SYSTEM_PAGES - 1`), then press `Delete` to cancel the job; keep Overview first and Jobs last in [`kernel/activity.inc`](kernel/activity.inc).
9. **Zero warnings, zero stubs.** All C/C++ code must compile cleanly under `-Wall -Wextra` with complete, bounded implementations.

## Directory & Subsystem Map

| Path | Responsibility |
| --- | --- |
| [`boot/`](boot) | `boot.asm` (512 B MBR stage 1), `stage2.asm` (VibeBoot 2.0 32-bit VBE boot manager, snapshot rollback & dual-extent loader with `VBKSPAN1`), `iso_boot.asm` (4 KiB El Torito + Hybrid USB MBR installer bootloader with `VIBEISO1`/`VST1`). |
| [`kernel/kernel.c`](kernel/kernel.c) | Main 32-bit kernel entry (`kmain`), IDT/PIC/PIT 1 kHz timer, ATA PIO, VibeFS2, PS/2 & VMware mouse, window manager, Terminal shell, Editor, Settings, and `.inc` composition root. |
| [`kernel/linker.ld`](kernel/linker.ld) | Linker script at `0x00100000` with DOOM mutable-data snapshot markers (`__doom_data_*`, `__doom_bss_*`, `__doom_defaults`), SHA-1 build ID (`__build_digest`), boot-extent assert, and `__bss_end < 0x800000` assert. |
| `kernel/*.inc` | Modular kernel subsystems included by `kernel.c`: `accounts.inc`, `login-ui.inc`, `signin.inc`, `session.inc`, `storage_check.inc`, `files.inc`, `editor_extra.inc`, `shell_extra.inc`, `settings_extra.inc`, `activity.inc`, `diag.inc`, `telemetry.inc`, `themes.inc`, `fonts.inc`, `font.inc`, `wallpaper.inc`, `glass.inc`, `a11y.inc`, `notify.inc`, `tray.inc`, `scroll.inc`, `pacing.inc`, `rtc.inc`, `help.inc`, `studio.inc`, `app_*.inc`, `player.inc`, `mixer.inc`, `sshd.inc`, `vpkg.inc`, `installer.inc`, `codex.inc`, `jobs.inc`, `svga.inc`, `workstation.inc`, `game-window.inc`. |
| [`kernel/ui/`](kernel/ui) | VibeUI immediate-mode framework: `core.inc` (layout, tokens, dual clip stack, 160-control pool, event ring), `widgets.inc` (0-byte-BSS desktop widgets), `clients.inc` (8-app `.rodata` client dispatch table), `native.inc` (Ring-3 VibeUI opcodes `10..17`). |
| [`kernel/gpu/`](kernel/gpu) | VirtIO-GPU PCI transport (`transport.c`), scanout & 9-layer resource manager (`scanout.c`), VirGL 3D TGSI shaders & command encoder (`virgl.c`, `shaders.h`, `constants.h`), desktop integration (`desktop.inc`, `layers.inc`). |
| [`kernel/net/`](kernel/net) | PCI E1000 driver (`ethernet.c`), lwIP config (`lwipopts.h`, `net.mk`), BearSSL TLS (`tls.c`, `anchors.h`), HTTP/1.1 + Wuffs gzip/PNG/JPEG (`http.c`, `cookies.c`, `picture.c`, `document.c`), SSH-2 server (`sshd.c`, `sshd.h`), Browser UI (`browser.inc`, `chrome.inc`, `forms.inc`, `paint.inc`, `libweb.inc`, `resources.inc`, `rich.inc`, `preferences.inc`). |
| [`kernel/x64/`](kernel/x64) | 64-bit Ring-3 subsystem: syscall ABI (`abi.h`), long-mode thunk (`enter.asm`, `enter.h`), 4 KiB W^X paging for 2 isolated slots (`paging.c`), static ELF64 loader (`elf.c`, `elf.h`), syscall dispatcher (`syscall.c`, `syscall.h`), kernel services & `/proc/*` (`services.inc`), scheduler (`process.inc`), 640×360 canvas (`canvas.inc`). |
| [`kernel/audio.c`](kernel/audio.c), [`kernel/audio.h`](kernel/audio.h) | PIT-IRQ 48 kHz 16-bit stereo Intel HDA driver, 4 concurrent WAV tracks, 16 DOOM SFX channels, 4-voice integer synth, 4,096-frame Ring-3 PCM ring, 6 named buses with Vol/Mute/Solo/Pan/VU. |
| [`kernel/appfs.c`](kernel/appfs.c), [`kernel/appfs.h`](kernel/appfs.h) | Read-only AppFS volume driver (`VIBEAPP1` at LBA `262144`, binary search over sorted 256 B entries, IEEE CRC-32 verification). |
| [`kernel/doom/`](kernel/doom) | Embedded freestanding DOOM runtime (`platform.c`, `runtime.c`, `sound.c`, `music.c`, `doom.mk`, private `include/` shims). |
| [`user/`](user) | Static x86-64 ELF64 applications (`user.mk`, `user.ld`, `start.S`, `vibe.h`, `vibe_util.h`, `art_gfx.h`), compilers (`cc.c`, `vibe.c`, `lang/backend.h`), ArtCraft Creative Suite, Vibe Studio / System GUIs (`vibethemes.c`, `vibemixer.c`, `vibedebug.c`, `vibeupdate.c`, `vibehub.c`, etc.), CLI tools, and `samples/`. |
| [`ports/ladybird/`](ports/ladybird) | Optional Ladybird LibWeb/LibURL/LibJS port (`port.mk`, `main.cpp`, `*.rs`, `url/`, `js/`, `style/`, `layout/`). |
| [`scripts/`](scripts) | Image/asset builders (`build-image.py`, `appfs.py`, `build-iso.py`, `build-help.py`, `build-vpkg.py`, `build-wallpapers.py`, `gen-system-fonts.py`, `doom-assets.py`, `package-vm.py`, `disk_access.py`, `account-repair.py`), VM launchers (`run-workstation.py`, `codex-bridge.py`, `mkvmdk.sh`, `mkvmx.sh`), and end-to-end QEMU/Workstation QA suites (`test-*.py`). |
| [`tests/`](tests) | Fast host-side unit tests (`test_shell.py`, `test_disk_images.py`, `test_accounts.py`, `test_account_repair.py`, `test_appfs.py`, `test_codex_bridge.py`, `test-elf64.c`, `test-syscall.c`, `test-vibecc.c`, `test-vibe.c`, `test-vibeui.c`, `test-sshd.c`, `test-audio-mixer.c`, `test-telemetry.c`, `test-vpkg.c`, `wm-check.c`, `scroll-check.c`, `virgl-render.c`). |
| [`docs/`](docs) | Architecture, protocol, and user guides plus offline Help chapters (`docs/help/*.md`). |
| [`assets/`](assets) | Wallpaper source art (`assets/wallpapers/*.jpg`); downloaded Freedoom IWADs are gitignored. |

## Quick Build & Test Commands

Always pass `BUILD_DIR=<work-dir>` when testing changes so existing user images remain untouched.

### Build & Packaging

```sh
# Standard disk image (kernel + AppFS userland + Help book) and VMware VM files
make -j8 image
make -j8 vmware

# Accelerated Ladybird build (sets WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1 automatically)
make ladybird-source            # One-time network fetch of pinned Ladybird tree
make -j8 ladybird-image
make -j8 package-ladybird       # Portable ZIP with clean disk, VMDK, VMX, Freedoom

# Install Freedoom IWAD (or WAD=/abs/path/doom.wad) into the disk image
make doom-image

# Build hybrid El Torito CD/DVD + USB MBR installer ISO
python3 scripts/build-iso.py <out-dir>/vibeos-installer.iso --build <BUILD_DIR> --image <BUILD_DIR>/vibeos.img
# (Use `make iso` where wired in your build branch.)
```

### Launch VMs

```sh
make run                        # QEMU standard VGA + HD Audio
make run-gl                     # QEMU virtio-vga-gl (VirGL 3D) + SDL GL
make run-ladybird               # QEMU GL on accelerated Ladybird build
make run-workstation            # VMware Workstation GUI
make run-codex                  # VMware Workstation + COM2 Codex host bridge
```

### Host Unit & Native ABI Tests (Fast, No QEMU)

```sh
make test-unit                  # Shell/VibeFS (ASan), disk preservation, accounts, Codex bridge, VibeCC, WM/scroll, DOOM runtime, native ELF64/syscalls
make test-native                # AppFS packing, ELF64 loader validation, Ring-3 syscall validator
make test-http                  # HTTP/1.1 parser & framing tests
make test-virgl                 # Host virglrenderer shader/encode verification
python3 tests/test_disk_images.py --boot  # Boots both kernel extents in qemu-system-i386

# Standalone host C subsystem tests (compile to a scratch binary outside the repo tree or in <BUILD_DIR>)
gcc -O2 -Wall -Wextra -Werror -DAUDIO_HOST_TEST tests/test-audio-mixer.c -o /tmp/test-audio-mixer && /tmp/test-audio-mixer
gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test-telemetry.c -o /tmp/test-telemetry && /tmp/test-telemetry
gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test-vpkg.c -o /tmp/test-vpkg && /tmp/test-vpkg
```

### End-to-End QEMU & VMware QA Suites

```sh
# Core Makefile guest suites
make test                       # test-unit + scripts/test-os.py
make test-user                  # Native ELF64 isolation & fault/preemption tests
make test-vibecc                # In-guest C compiler (VibeCC)
make test-canvas                # 640x360 canvas graphics & input
make test-login                 # Local accounts, sign-in, lock & volume isolation
make test-help                  # Offline Help book viewer
make test-graphics              # VirGL 3D compositor & GPU submissions
make test-svga                  # VMware SVGA II 2D FIFO
make test-jobs                  # 32-bit Ring-3 document job fault/cancel
make test-session               # Multi-minute overlapping desktop/network/DOOM/cold-boot stress
make test-libweb                # Ladybird LibWeb/LibURL/LibJS host + guest tests

# Feature & ecosystem QA suites (run against a disposable copy; never mutate source image)
python3 scripts/test-vibe.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-vibeui.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-ssh.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-artcraft.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-themes-mixer-telemetry.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-update-rollback.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-all-apps.py <DISK_IMAGE> --output <OUT_DIR>
python3 scripts/test-workstation-browser.py <DISK_IMAGE> --click --bench --codex-stub --canvas --output <OUT_DIR>
# (Use `make test-vibe`, `make test-vibeui`, `make test-ssh`, `make test-artcraft` where wired.)
```

## Deeper Documentation

- **Agent Engineering Reference**: [`docs/AGENT-HANDBOOK.md`](docs/AGENT-HANDBOOK.md) — exact physical memory map, syscall table (`0..10`, `VIBE_CANVAS` `0..18`, `VIBE_AUDIO` `0..7`), all `/proc/*` and `/etc/*` files, test-slice invariants, and step-by-step guides to adding ELF64 apps and kernel `.inc` modules.
- **Troubleshooting & Repair Runbooks**: [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md) — symptom-to-fix playbooks for VibeBoot 2.0, linker/BSS/`__udivdi3`, VibeFS/AppFS, SSH-2, Audio Mixer, Themes/Fonts, ELF64 faults, `vpkg`/`sysupdate`, and Workstation vs. QEMU.
- **Operations Runbook & Future Roadmap**: [`docs/RUNBOOK.md`](docs/RUNBOOK.md) — unstarted/future work backlog, standard & Ladybird release build steps, hybrid bare-metal/VMware ISO creation & USB flashing, VibeBoot 2.0 snapshot/rollback workflow, and full QA verification matrix.
- **Exact Disk & ISO Sector Map**: [`docs/DISK-LAYOUT.md`](docs/DISK-LAYOUT.md) — sector-by-sector LBA, byte offset, magic, and owner map for `vibeos.img` and `vibeos-installer.iso`.
- **Architecture & Subsystem Docs**: [`docs/PLAN.md`](docs/PLAN.md), [`docs/UI.md`](docs/UI.md), [`docs/ARTCRAFT.md`](docs/ARTCRAFT.md), [`docs/SYSTEM-FEATURES.md`](docs/SYSTEM-FEATURES.md), [`docs/VIBE.md`](docs/VIBE.md), [`docs/VIBECC.md`](docs/VIBECC.md), [`docs/CODEX-BRIDGE.md`](docs/CODEX-BRIDGE.md), [`docs/ACCOUNTS.md`](docs/ACCOUNTS.md), [`docs/LADYBIRD.md`](docs/LADYBIRD.md), [`docs/GRAPHICS-TEST.md`](docs/GRAPHICS-TEST.md), [`user/README.md`](user/README.md).
