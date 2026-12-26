# VibeOS Verification Report

## Latest Release — Accelerated Desktop, Native Userland & Systems Suite

The latest accelerated image (`build/accelerated/vibeos.img` and portable package
`build/accelerated/vibeos-desktop.zip`) uses guest build **`af08e0862ab5`** with
a 512 MiB BIOS/IDE/E1000/HDA VM configuration.

- **Kernel footprint**: `kernel.elf` `text=1,680,100 B`, `data=62,700 B`,
  `bss=4,795,292 B` (`__bss_end = 0x0073db9c`, ~777 KiB free headroom below the
  `0x00800000` backbuffer boundary); `kernel.bin = 1,745,612 B` (55.6% of the
  3,137,024 B dual-extent ceiling); `stage2.bin = 4,096 B` (`VBKSPAN1` intact);
  `/share/help.vhb = 134,047 B` (51.1% of 256 KiB cap).
- **Zero compiler warnings**: Clean compilation across all 32-bit kernel
  translation units (`-Wall -Wextra -O2`, zero 64-bit divmod references) and
  all 126 static x86-64 Ring-3 ELF64 applications (`-Wall -Wextra -Werror`,
  zero undefined symbols, zero privileged/AVX/x87 instructions).

## Real VMware Workstation 26.0.1 Verification

Verified on **VMware Workstation 26.0.1 build 25688693** directly from the
freshly generated portable ZIP (`build/accelerated/vibeos-desktop.zip`,
Build ID `af08e0862ab5`, 1280×800, 512 MiB RAM, SVGA II + E1000 NAT + HD Audio
+ COM2 Codex bridge):

| Check | Measured Result |
| --- | --- |
| Account creation & login | Passed (`login: True`) |
| Offline LibWeb guide & vmnet8 HTTP/CSS/JS | Passed (`rich: True`, `click: True`, fetched `/guide.html`, `/theme.css`, `/app.js`) |
| COM2 Codex bridge & VibeCC C compile/run | Passed (`codex_stub: True`) |
| 640×360 Ring-3 Canvas (`palette.c`) | Passed (`canvas: True`) |
| Vibe 0.1 compiler (`orbit.vibe` + Codex Vibe gen) | Passed (`vibe: True`) |
| 60 Hz full desktop redraw benchmark (5 s) | **300 frames**, `60.0 FPS`, `work_ms=608`, `max_ms=3 ms`, **0 missed slots** |
| 120 Hz full desktop redraw benchmark (5 s) | **600 frames**, `120.0 FPS`, `work_ms=1848`, `max_ms=5 ms`, **0 missed slots** |
| Clean ACPI power-off | Passed (`shutdown: True`) |

## Host Unit, Sanitizer & ABI Suites (19/19 Passed)

All fast host-side checks compile and pass with AddressSanitizer + UBSan where
applicable:

| Suite | Coverage & Measured Result |
| --- | --- |
| `tests/test_shell.py` | **5,648** shell/VibeFS assertions including **3,000** parser fuzz cases (ASan+UBSan) |
| `tests/test_disk_images.py --boot` | **117** checks across boot/extent layout, preservation, IWAD, and QEMU dual-extent boot |
| `tests/test_appfs.py` | **280** AppFS packing, binary search, and CRC-32 checks |
| `tests/test-elf64.c` & `tests/test-syscall.c` | Validated all **126** static ELF64 executables + W^X/bounds/syscall checks |
| `tests/wm-check.c` & `tests/scroll-check.c` | Freestanding `-m32` window manager, snapping, focus, and scroll math |
| `tests/test_accounts.py` & `test_account_repair.py` | PBKDF2, login backoff, journal atomicity, offline repair |
| `tests/test_codex_bridge.py` | **10/10** COM2 Codex protocol tests |
| `tests/test-vibecc.c` & `tests/test-vibe.c` | VibeCC & **66** Vibe 0.1 compiler, ownership, and ELF64 checks |
| `tests/test-vibeui.c` | **793** VibeUI layout, focus, widget, scroll, and bounds checks |
| `tests/test-audio-mixer.c` | **10/10** 6-bus mixer, pan/solo/mute, synth, and WAV track suites |
| `tests/test-telemetry.c` | **1,256** klog ring & telemetry counter checks (ASan+UBSan) |
| `tests/test-vpkg.c` | **1,955** package format, dependency, and manifest checks (ASan+UBSan) |
| `tests/test-snapshot.c` | **7/7** split-extent snapshot, CRC-32, corruption refusal, and `.vku` suites (ASan+UBSan) |
| `tests/test-sshd.c` | **9/9** real OpenSSH client handshakes, auth, exec, and channel suites (ASan+UBSan) |
| `tests/doom-runtime-test.c`, `check-http.py`, `test-virgl` | Freestanding DOOM runtime, HTTP/1.1 parser, host `virglrenderer` shader/encode |

## End-to-End QEMU KVM Suites (100% Passed)

| Suite | Observed Outcome |
| --- | --- |
| `scripts/test-all-apps.py --gui-sample` | **126/126** ELF64 apps passed (`0` failures, `0` aborts, `0` kernel faults; includes `git`, `cc`, `vibe`, ArtCraft, studios, CLI) + **12/12** live 640×360 GUI launches |
| `scripts/test-artcraft.py` | **20/20** ArtCraft ELF64 binaries, **20/20** `--help` & `--self-test`, **15/15** live GUI launches, **7/7** verified VibeFS exports (BMP, WAV, OBJ, CSV, PDF) |
| `scripts/test-ssh.py` | Real host `OpenSSH_10.6p2` -> VibeOS `sshd`: wrong-password rejection, single & multi-command exec (`uname; ls /bin; cat /proc/telemetry`), interactive PTY shell, `ssh_connects=4`, `ssh_auth_ok=3`, `ssh_auth_fail=1`, 0 faults (24.9 s) |
| `scripts/test-themes-mixer-telemetry.py` | Verified **14** `.vwp` wallpapers, **6** theme transitions, **4** wallpaper modes, live font pixel diffs, **6-bus** `/proc/mixer`, `vibemixer` self-test & live GUI, `klog`/`debug selftest`/`/proc/telemetry`, and cold-reboot persistence (95.0 s) |
| `scripts/test-update-rollback.py` | All **7** phases across **4** boots: `vpkg` install/persist/upgrade (`1.0.0 -> 2.0.0`)/remove, snapshot create + CRC-32 verify, `.vku` kernel self-update, `vibeupdate --self-test`, and live **`stage2.asm` VibeBoot 2.0** COM1 serial rollback (`VB: slot=1` -> `booted slot 1`) |
| `scripts/test-iso-install.py` | Booted hybrid El Torito/USB installer ISO (`BOOT_FLAG_INSTALLER`) with Live ISO AppFS mounting (161 files), multi-channel IDE scan, safety refusals, `vibeinstall --self-test`, full sector + CRC-32 install to blank 160 MiB target disk, and direct HDD cold boot without ISO |
| `scripts/test-antigravity-suite.py` | Shell tools, storage verification, `diag`/`notify`/`a11y`, Studio GUI/Settings/System/Help, 17 ELF64 CLI binaries, and cold-reboot persistence (142.3 s) |
| `scripts/test-libweb.py`, `test-ladybird-entities.py`, `test-libweb-dual.py`, `test-browser-rich.py` | **130** WPT + **24** local LibURL cases, **288** LibJS AST statement kinds (97 fixtures), **4,467** HTML entity cases, concurrent dual-slot LibWeb + Terminal (and 256 MiB fallback), compressed HTML/CSS, PNG/JPEG images, interactive JS, cookies, GET/POST forms, and same-origin checks |
| `scripts/test-graphics.py` | VGA 60/120 Hz (`59.95` / `119.88` host FPS, **0** missed slots) & VirGL SDL 60/120 Hz (`59.94` / `119.83` Wayland buffers/s, **0** missed slots, AMD `amdgpu/gfx` verified) |
| `scripts/test-svga.py` | Extended FIFO fences, partial drain, timeout recovery, **71** SVGA II updates, **5,128** tile copies, **2** FIFO wraps, display preview & rollback |
| `scripts/test-audio.py` | 48 kHz stereo PCM (test peaks `5500` at 100%, `2200` at 40%, muted `0`), Freedoom score (`2758`) & SFX (`3276`), WAV/MIDI playback, persistence, and 2 clean Quit/relaunch cycles |
| `scripts/test-session.py` | **195.7 s** multi-app stress session (**138** window cycles, network, DOOM, busy worker cancellation, dirty-save shutdown, cold boot verification) |
| Core suites (`test-os`, `test-desktop`, `test-files`, `test-jobs`, `test-login`, `test-help`, `test-user`, `test-canvas`, `test-vibecc`, `test-vibe`, `test-vibeui`) | All passed (`0` failures, `0` kernel faults) |

## Repeat the Checks

Always run experiments in an isolated `BUILD_DIR` (never run `make clean` on a
directory containing user data). See [`docs/RUNBOOK.md`](RUNBOOK.md) for the
complete command matrix and release/ISO instructions.

```sh
# Standard build + unit/native checks
make -j8 BUILD_DIR=build/qa image test-unit test-native

# Accelerated Ladybird build + portable VMware package
make -j8 ladybird-image package-ladybird
make test-libweb test-libweb-dual test-browser-rich

# Real VMware Workstation end-to-end verification (pass an open vmnet8 port if firewalled)
python3 scripts/test-workstation-browser.py build/accelerated/vibeos-desktop.zip \
  --click --bench --codex-stub --canvas --vibe --port 53317 \
  --output build/workstation-check/final
```

## Known Limits & Deferred Roadmap

Current architectural bounds (`FS_MAX_NODES = 64`, `FS_FILE_MAX = 65536`,
Legacy BIOS/IDE boot, TLS 1.2, single display) and unstarted future work items
(UEFI/AHCI/NVMe/xHCI, remote signed `vpkg` repos, SSH pubkey/SFTP, `git` smart
network transport, VibeFS3, SMP) are documented in
[`docs/RUNBOOK.md`](RUNBOOK.md).
