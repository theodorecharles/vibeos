# VibeOS Troubleshooting & Repair Playbooks

Actionable **Symptom -> Diagnosis -> Exact Fix** runbooks for Ted and AI coding agents (Codex / Claude) debugging VibeOS on the host or inside the guest.

---

## 1. Boot Hangs, `stage2.asm` Prints `!`, or Kernel Won't Boot

### Symptoms
- COM1 prints a single `!` and halts (`fail:` in [`boot/stage2.asm`](../boot/stage2.asm)).
- BIOS prints `VibeOS: stage two disk read failed` ([`boot/boot.asm`](../boot/boot.asm)).
- After a kernel edit or `sysupdate apply`, the VM hangs or faults before reaching the login screen.
- Hybrid ISO prints `VibeOS ISO: stage0 load failed`, `ERR: Bad VIBEISO1 header`, or `ERR: CRC32 mismatch!` ([`boot/iso_boot.asm`](../boot/iso_boot.asm)).

### Diagnosis
1. **Check disk bootloader & kernel sector bounds on the host:**
   ```sh
   stat -c%s <BUILD_DIR>/boot.bin     # Must be exactly 512 bytes (ending 0x55 0xAA)
   stat -c%s <BUILD_DIR>/stage2.bin   # Must be <= 4096 bytes with 'VBKSPAN1' at offset 4072
   stat -c%s <BUILD_DIR>/kernel.bin   # Must be 1 .. 3,137,024 bytes (6,127 sectors)
   python3 tests/test_disk_images.py --boot
   ```
2. **Inspect VibeBoot 2.0 pre-boot state:** Hold a key at power-on (or send a byte over COM1, or enable `snapshot menu on` in Terminal) to open the **VibeBoot 2.0** boot manager. Press `I` to open the pre-boot **Hardware, E820 & Snapshot Inspector** (`E820`, `FB`, `Font`, `Meta: pending/attempts/rollback`, and `Slot #1..#3 LBA/SEC/CRC`).
3. **Check disk attachment:** VibeOS disk boot requires the disk on **Primary IDE Master** (`0x1F0`, drive `0xE0`; QEMU `-drive file=...,format=raw,if=ide`, VMware `ide0:0`). AHCI/NVMe/SCSI boot disks are not supported by `stage2.asm`.

### Exact Fixes
- **Boot an earlier known-good snapshot immediately (VibeBoot 2.0):**
  - On screen or over COM1 serial, press `1`, `2`, or `3` (or `Up`/`Down` + `Enter`) to boot a verified snapshot from `LBA 147460..166028`.
  - Toggle boot diagnostic flags before hitting `Enter`: `[V]` Verbose logging, `[S]` Safe/Recovery mode, `[H]` High-Contrast mode, `[R]` Reboot.
- **Automatic failed-update rollback:** If `sysupdate apply` installed a broken kernel, VibeBoot 2.0 tracks `boot_attempts` in `SNAP_META_LBA` (`LBA 147456`). After **2 unconfirmed failed boots**, the 3rd boot automatically rolls back to the pre-update safety snapshot (`VibeBoot: AUTO-ROLLBACK`).
- **Make a rollback permanent once back in Terminal:**
  ```text
  snapshot list
  snapshot verify
  snapshot rollback
  ```
- **Rebuild mismatched `stage2.bin` + `kernel.bin`:** `stage2.bin` bakes `KERNEL_SECTORS` into its `VBKSPAN1` trailer. Always rebuild both via `make BUILD_DIR=<work-dir> image` so `scripts/build-image.py` verifies extent alignment atomically.
- **Hybrid ISO failure:** Rebuild with `python3 scripts/build-iso.py <out.iso> --build <BUILD_DIR> --image <BUILD_DIR>/vibeos.img`, which independently verifies the Hybrid MBR (`0x55AA`, `bi_pvd == 0`, partition type `0x17`), El Torito catalog, `VIBEISO1`/`VST1` markers, and `VIBEOS/KERNEL.BIN` CRC-32 before publishing.

---

## 2. Linker & Image-Build Errors (`__bss_end`, Extents, `__udivdi3`, Locked Disk)

### Symptoms
- `ld: Kernel overlaps graphics buffers` (`ASSERT(__bss_end < 0x800000)` in [`kernel/linker.ld`](../kernel/linker.ld)).
- `ld: Kernel loadable sections exceed the boot extents` (`__bss_start - 0x100000 > 6127 * 512`).
- `undefined reference to '__udivdi3'`, `'__divdi3'`, `'__umoddi3'`, or `'__moddi3'`.
- `image: VMware holds this VM`, `image: Disk is open`, or `image: Kernel extension would overwrite unrecognized disk data`.

### Diagnosis
```sh
# Inspect section sizes & largest symbols in kernel.elf
size <BUILD_DIR>/kernel.elf
nm --size-sort -r <BUILD_DIR>/kernel.elf | head -n 30

# Locate objects calling missing libgcc 64-bit div/mod helpers
nm -u <BUILD_DIR>/*.o <BUILD_DIR>/*/*.o 2>/dev/null | grep -E 'divdi3|moddi3'
```

### Exact Fixes
- **`__bss_end >= 0x800000` (BSS overflow):**
  1. Shrink large static arrays in `kernel/*.inc` (check `_Static_assert` budgets).
  2. Move studio/UI/tool buffers into Ring-3 ELF64 apps under `user/` using `vibe_alloc()` (0 bytes of kernel RAM).
  3. For kernel-owned graphics/media caches, only use already-reserved E820-checked physical arenas (see [`AGENT-HANDBOOK.md`](AGENT-HANDBOOK.md#1-exact-physical-memory-map)).
- **Loadable image `> 6,127` sectors (`3,137,024` B):**
  - Check large `.rodata` arrays with `nm --size-sort -r`; move read-only datasets, fonts, wallpapers, and docs onto AppFS (`/share/*`).
- **Undefined `__udivdi3`/`__divdi3`/`__umoddi3`/`__moddi3`:**
  - Replace 64-bit (`unsigned long long` / `uint64_t`) `/` and `%` in `-m32` kernel code with 32-bit `u32`/`i32` arithmetic, power-of-two bit shifts, or a small shift-subtract `u64` divmod helper.
- **`build-image.py` / `offline_disk` refusal:**
  - Shut down the running or suspended VM completely (`F1 -> Power` inside VibeOS, never while VMware holds `.vmx.lck` or `checkpoint.vmState`).
  - If `build-image.py` reports non-zero unrecognized data in `LBA 4096..8190` or at `LBA 262144+`, **do not force-overwrite** — build into a separate `BUILD_DIR=<work-dir>` and inspect the existing disk first.

---

## 3. VibeFS2 Corruption, Full Volume (`FS_MAX_NODES = 64`), or Account Lockout

### Symptoms
- Saving fails with `ENOSPC` / `Failed to save /etc/...` or `vibe_save_file` returns `-28` (`-VIBE_ENOSPC`).
- Files missing, corrupted, or volume fails to mount on sign-in.
- Login screen reports `Account storage unavailable`.

### Diagnosis (Inside VibeOS Terminal)
```text
df
diskinfo
fsck
fsmanifest verify
appfsck
cat /proc/files
```
Remember: each account's VibeFS2 volume holds **at most 64 nodes total** (`FS_ROOT` + 63 files/directories, including all `/etc/*` configs) and **at most 64 KiB per file** (`FS_FILE_MAX = 65536`).

### Exact Fixes
- **Volume full (63/63 nodes used):**
  - Inspect `/proc/files` or `ls /home/user` and `ls /Downloads`, then remove unused drafts, test exports, or temporary executables (`rm /home/user/<old>`).
  - Run `df` to confirm free nodes before creating new files or compiling with `cc` / `vibe build`.
- **VibeFS metadata errors (orphans, cycles, bad LBAs, duplicate names):**
  ```text
  fsck repair
  fsck verify on        # Enable read-after-write sector verification
  crc32 /home/user/<file>
  fsmanifest save       # Snapshot known-good CRC-32 baseline to /etc/fs-manifest.txt
  ```
- **AppFS checksum failure (`appfsck` reports `FAIL`):**
  - Shut down the VM and rebuild the read-only AppFS tail atomically via `make BUILD_DIR=<work-dir> image` (preserves accounts, VibeFS banks, IWAD, snapshots, `vpkg`, and DOOM saves).
- **Corrupted account journal (`LBA 3584..3711`, `Account storage unavailable`):**
  - Power off the VM, back up `vibeos.img`, and run the offline repair tool (see [`ACCOUNTS.md`](ACCOUNTS.md)):
    ```sh
    python3 scripts/account-repair.py <BUILD_DIR>/vibeos.img
    python3 tests/test_account_repair.py
    ```

---

## 4. SSH-2 (`sshd`) Connection Refused, Timeout, or Auth Failure

### Symptoms
- Host `ssh -p 2222 user@127.0.0.1` returns `Connection refused`, hangs, or rejects a valid password.
- OpenSSH refuses to connect with `REMOTE HOST IDENTIFICATION HAS CHANGED`.

### Diagnosis
1. **Inside VibeOS Terminal:**
   ```text
   net
   sshd status
   debug trace ssh on
   log tag ssh
   telemetry
   ```
2. **Check active account & limits (`kernel/sshd.inc`):**
   - `sshd_kernel_auth()` ONLY accepts the **currently mounted/signed-in (or locked) local account** (`idx == active`) to preserve single-mounted-home-volume isolation. You cannot SSH in as Account 1 while Account 0 is signed in.
   - Passwords must be `>= 8` printable ASCII characters (`ACCOUNT_PASSWORD_MIN = 8`); failed attempts trigger per-account exponential backoff (`1 s` -> `2 s` -> `4 s` -> `8 s` -> `16 s` -> `32 s`).
   - Maximum simultaneous connections is `SSHD_MAX_CONNS = 2`.

### Exact Fixes
- **Network not ready / daemon stopped:**
  - Verify `net` shows an IPv4 address (QEMU SLIRP `10.0.2.15`, VMware NAT `vmnet8` subnet). If VMware NAT is down on Linux: `sudo systemctl start vmware-networks`.
  - Run `sshd start` (or `sshd port 22` if moved).
- **QEMU port forwarding missing:**
  - Standard `make run` does not add `hostfwd` by default; pass `-nic user,model=e1000,hostfwd=tcp:127.0.0.1:2222-:22` when launching QEMU for host SSH access, then connect with `ssh -p 2222 <user>@127.0.0.1`.
  - On VMware Workstation, connect directly to the guest IP shown by `net`: `ssh <user>@<guest-ip>`.
- **Host key mismatch after `sshd keygen`:**
  - `sshd keygen` generates a fresh NIST P-256 key and saves it to `/etc/ssh_host_ecdsa_key`. Clear the cached host entry on the client:
    ```sh
    ssh-keygen -R "[127.0.0.1]:2222"
    ```
- **Verify protocol & crypto engine end-to-end:**
  - Run the guest QEMU suite: `python3 scripts/test-ssh.py <DISK_IMAGE> --output <OUT_DIR>`.
  - Compile and run the host loopback harness (`tests/test-sshd.c`) against `kernel/net/sshd.c` and BearSSL with `-DSSHD_HOST_TEST`.

---

## 5. Audio Silent, Missing Hardware, or Distorted

### Symptoms
- No sound from Music Player, DOOM, `mixer chord`, or native ELF64 audio apps (`vibepiano`, `vibedrums`, `soundcraft`, `vibemixer`).
- Crackling, dropouts, or `No HD Audio controller`.

### Diagnosis (Inside VibeOS Terminal)
```text
mixer status
cat /proc/mixer
telemetry
```

### Exact Fixes
1. **Check the `#1` gotcha — Solo isolation (`[SOLO]` in `mixer status`):**
   - If **any** bus (`0..5`) has Solo enabled, **every non-soloed bus is muted**!
   - Clear with `mixer solo <bus> off` or restore all defaults with `mixer reset`.
2. **Check Master & per-bus Mute / Volume:**
   ```text
   mixer mute master off
   mixer set master 80
   mixer mute synth off
   mixer chord             # Auditions 4-voice Cmaj7 across Synth, Music, System, Native
   mixer test system       # Auditions System Alerts bus
   ```
3. **Check virtual hardware (`audio_available() == 0`):**
   - VibeOS drives Intel HD Audio (`PCI 0x0403`).
   - **QEMU**: Ensure `-audiodev pipewire,id=vibe` (or `pa`/`alsa`/`none`) plus `-device intel-hda -device hda-output,audiodev=vibe` are present (all included in `make run` / `make run-gl`).
   - **VMware Workstation**: Ensure `sound.present = "TRUE"` and `sound.virtualDev = "hdaudio"` in `vibeos.vmx`.
4. **Distortion / underruns:**
   - Check `audio_underruns` in `telemetry` and `native_queued` in `/proc/mixer`. Lower overloaded bus gains (`mixer set <bus> 70`) or check if KVM acceleration is active (`-accel kvm` vs slow `-accel tcg`).
5. **Verify mixer math on host & guest:**
   ```sh
   gcc -O2 -Wall -Wextra -Werror -DAUDIO_HOST_TEST tests/test-audio-mixer.c -o /tmp/test-audio-mixer && /tmp/test-audio-mixer
   make BUILD_DIR=<work-dir> test-audio
   ```

---

## 6. Theme, Wallpaper, Font, or Contrast Glitches

### Symptoms
- Desktop looks pure black-and-white with `#FFFF00` yellow borders regardless of selected theme.
- Wallpaper shows procedural folds instead of a Nano Banana `.vwp` image.
- Font looks unexpected or unreadable after experiments.

### Diagnosis (Inside VibeOS Terminal)
```text
a11y status
theme status
wallpaper status
font status
debug mem
```

### Exact Fixes
- **Stuck in black/white `#FFFF00` palette:** High Contrast accessibility mode (`a11y_high_contrast` in `/etc/a11y.cfg`) intentionally overrides all 10 themes without deleting your saved theme. Disable it:
  ```text
  a11y contrast off
  # Or reset all 7 accessibility toggles (contrast, cursor, bold, sticky, motion, bell, loupe):
  a11y reset
  ```
- **Wallpaper falling back to procedural folds (`(missing; folds fallback)`):**
  - Check AppFS for `/share/wallpapers/*.vwp` via `wallpaper list` or `appfsck`.
  - Check `debug mem` to verify the 8 MiB Wallpaper Arena (`0x06800000..0x06FFFFFF`) shows `[OK]` (requires `>= 128 MiB` RAM).
  - Switch or reset mode live:
    ```text
    theme list
    theme glacier
    wallpaper mode image
    wallpaper reset
    ```
- **Restore default font:**
  ```text
  font list
  font set sans
  ```
- **Interactive inspection & automated verification:** Run `run vibethemes` inside VibeOS, or on the host run `python3 scripts/test-themes-mixer-telemetry.py <DISK_IMAGE> --output <OUT_DIR>`.

---

## 7. ELF64 App Crash, Fault, Timeout, or Syscall Errors

### Symptoms
- `ELF64 requires x86-64 with NX and 256 MiB RAM.`
- `ELF64: fault 14` (Page Fault) or `ELF64: fault 6` (Invalid Opcode).
- `ELF64: timed out`.
- Native app fails saving with `-17` (`-VIBE_EEXIST`), `-13` (`-VIBE_EACCES`), or `-28` (`-VIBE_ENOSPC`).

### Diagnosis
```text
# Inside VibeOS Terminal
debug status
debug mem
debug heap
log tag x64
telemetry
run file /bin/<app>
run hexstudio /bin/<app>
run probe
run vibedebug
```

### Exact Fixes
- **ELF64 unavailable:** Boot on a 64-bit VM (`qemu-system-x86_64`, VMware `guestOS = "other-64"`) with `>= 256 MiB` RAM (`512 MiB` required for 2 concurrent slots: Terminal + Browser `/bin/lady`).
- **`ELF64: fault 14` (Page Fault):**
  - Caused by NULL/wild pointer dereference, stack overflow into the `0x0BEFF000` guard page, writing to `.text`/`.rodata` (W^X), or executing from stack/heap (NX).
  - Run `run fault` / `run fault write` / `run fault x` to verify kernel fault isolation is healthy, then audit array bounds and pointer arithmetic in `user/<app>.c`.
- **`ELF64: fault 6` (Invalid Opcode):**
  - Recompile with exact `USER_FLAGS` from [`user/user.mk`](../user/user.mk) (`-m64 -mno-red-zone`, baseline x86-64 SSE2 — never `-march=native` or AVX instructions).
- **`ELF64: timed out`:**
  - Non-canvas tasks hit `NATIVE_TICKS = 2000` ticks, `100,000` syscalls, or `10,000 ms` active wall time.
  - Interactive GUI apps must present a frame (`vibe_show()` / `ag_present()` / `vibe_ui_end()`) so `canvas.visible == 1`, and yield with `vibe_sleep(16)` in their event loop so the 10-second rolling budget renews.
- **File & canvas error codes:**
  - `-VIBE_EEXIST` (`-17`): `vibe_save_file` never overwrites. Remove the old file first or choose a unique filename.
  - `-VIBE_EACCES` (`-13`): Save only under `/home/user/...`.
  - `-VIBE_ENOSPC` (`-28`): Either VibeFS hit 63/63 nodes (`df`), your `vibe_read_file` buffer is smaller than `vibe_file_size()` (stream with `vibe_pread_file()` for `> 64 KiB`), or a canvas frame exceeded 512 vector ops (use `VIBE_CANVAS_BLIT` / `art_gfx.h`).
- **Host & guest validation:**
  ```sh
  make BUILD_DIR=<work-dir> test-native          # Runs tests/test-elf64.c + tests/test-syscall.c
  python3 scripts/test-all-apps.py <DISK_IMAGE> --output <OUT_DIR>
  ```

---

## 8. `vpkg` Package Manager & `sysupdate` / Snapshot Failures

### Symptoms
- `vpkg install` fails with `VPKG_ERR_EXISTS`, `VPKG_ERR_HDR_CRC`, `VPKG_ERR_PAYLOAD_CRC`, `VPKG_ERR_TOO_LARGE`, `VPKG_ERR_FULL`, `VPKG_ERR_NO_SPACE`, or `VPKG_ERR_DB_CORRUPT`.
- `sysupdate apply` fails or remains `[PENDING]` after reboot.

### Diagnosis (Inside VibeOS Terminal)
```text
vpkg list
vpkg repo
vpkg verify
cat /proc/vpkg
snapshot list
snapshot verify
sysupdate status
cat /proc/snapshots
```

### Exact Fixes
- **Package already installed (`VPKG_ERR_EXISTS`):** Run `vpkg upgrade <pkg>` (or `vpkg remove <pkg>` then `vpkg install <pkg>`).
- **Package checksum or ELF error (`HDR_CRC` / `PAYLOAD_CRC` / `ELF` / `TOO_LARGE`):**
  - Payloads must be valid static x86-64 ELF64 (`e_type=2`, `e_machine=62`) between `64 B` and `512 KiB` (`VPKG_MAX_PAYLOAD = 524288`).
  - Repack and inspect on the host:
    ```sh
    python3 scripts/build-vpkg.py inspect <file.vpkg>
    ```
- **Package store full (`VPKG_ERR_FULL` / `VPKG_ERR_NO_SPACE`):**
  - Store at `LBA 168008..188415` (~9.96 MiB) holds at most `16` packages (`VPKG_MAX_PKGS = 16`). Remove unused packages with `vpkg remove <name>` (removing an overlay cleanly restores the underlying base `/bin/<name>` from AppFS).
- **Pending kernel update (`[PENDING]` in VibeBoot 2.0 or `sysupdate status`):**
  - Once you confirm display, input, and storage are healthy, run `sysupdate confirm` (or confirm inside `run vibeupdate`) to clear `pending_update` and `boot_attempts` in `LBA 147456`.
  - If the updated kernel is unstable, run `snapshot rollback` (or select Slot `1..3` in VibeBoot 2.0).
- **Run full verification:**
  ```sh
  gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test-vpkg.c -o /tmp/test-vpkg && /tmp/test-vpkg
  python3 scripts/test-update-rollback.py <DISK_IMAGE> --output <OUT_DIR>
  ```

---

## 9. VMware Workstation vs. QEMU Differences

| Subsystem | QEMU (`make run-gl` / `make run-ladybird`) | VMware Workstation (`make run-workstation` / `make run-codex`) |
| --- | --- | --- |
| **Graphics acceleration** | `virtio-vga-gl` -> **VirGL 3D** compositor (`kernel/gpu/`), hardware cursor, GPU 5×5 glass blur & 3D workspace turn (`video` reports VirGL). Requires host GL render node + SDL GL; fallback is `-vga std` software tiles. | **VMware SVGA II 2D FIFO** (`kernel/svga.inc`), CPU glass composition, automatic guest resize via **View -> Autosize -> Autofit Guest** (`kernel/workstation.inc`). |
| **Networking & SSH** | User-mode SLIRP NAT (`-nic user,model=e1000`); host is `10.0.2.2`, guest is `10.0.2.15`. Inbound SSH requires explicit `hostfwd=tcp:127.0.0.1:2222-:22`. | `vmnet8` NAT or Bridged LAN; check guest IP with `net` and SSH directly (`ssh user@<guest-ip>`). If NAT is offline on Linux host, run `sudo systemctl start vmware-networks`. |
| **Host clipboard** | Not wired via VMware backdoor. | Bidirectional text sync via `hostclip get` / `hostclip put` (depends on Workstation guest isolation settings). |
| **Codex COM2 bridge** | Start `scripts/codex-bridge.py --socket "$XDG_RUNTIME_DIR/vibeos/com2.sock"` first, keep COM1 `-serial stdio`, and append `-chardev socket,id=codex,path=... -serial chardev:codex`. | Run `make run-codex` or `python3 scripts/run-workstation.py <BUILD_DIR>/vibeos.vmx --codex` (creates temp Unix pipe, injects `serial1.*`, cleans up via `.codex-pipe` marker after shutdown). |
| **Safe test runners** | `make test-graphics`, `make test-svga`, `scripts/test-ssh.py`, `scripts/test-all-apps.py` | `make test-vmware`, `python3 scripts/test-workstation-browser.py <DISK_IMAGE> --output <OUT_DIR>` |

### Common Workstation + Codex Bridge Fixes
- **`codex status` times out in Terminal:** Confirm the VM was launched via `make run-codex` (or `run-workstation.py --codex`), you are signed in as the **VibeOS administrator** (Account 0), and the host CLI is signed in (`codex login status`). See [`CODEX-BRIDGE.md`](CODEX-BRIDGE.md).
- **`run-workstation.py` reports stale COM2 settings or `.codex-pipe`:** Power off the VM completely so `restore()` can remove the temporary `serial1.*` lines from `vibeos.vmx` on the next launch.
- **`vmrun` / `offline_disk` lock error:** Close VMware Workstation (do not merely suspend — `checkpoint.vmState` blocks image rebuilds) before running `make image` or `make vmware`.
