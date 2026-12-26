# VibeOS Operations Runbook & Future Work Backlog

This runbook serves two purposes:
1. **Future / Unstarted Work Backlog** — concrete engineering items intentionally deferred out of the current release, with architecture notes, existing hooks, and acceptance criteria so they can be picked up cleanly later.
2. **Operations, Release & Recovery Runbook** — repeatable procedures for building images, testing on QEMU and VMware Workstation, generating the hybrid bare-metal/VMware installer ISO, managing VibeBoot 2.0 snapshots and updates, and recovering a disk safely.

For low-level memory/syscall internals and symptom-to-fix playbooks, see:
- [`AGENTS.md`](../AGENTS.md) — root AI agent engineering contract and invariants
- [`docs/AGENT-HANDBOOK.md`](AGENT-HANDBOOK.md) — memory map, syscall ABI, `/proc/*`, and module guides
- [`docs/TROUBLESHOOTING.md`](TROUBLESHOOTING.md) — symptom-to-fix debugging playbooks
- [`docs/DISK-LAYOUT.md`](DISK-LAYOUT.md) — sector-by-sector disk and ISO layout

---

## Part 1 — Future & Unstarted Work Backlog

Items below are **not yet started** and are tracked here for future milestones. All current in-flight OS subsystems (VibeBoot 2.0, snapshot rollback, bare-metal/VMware installer, SSH-2 server, 10 dynamic themes + 14 wallpapers + 6 system fonts, 6-bus multi-track audio mixer, 8-tab Settings, structured logging/telemetry, `vpkg`/`sysupdate`, native `git` + `vibegit`, Vibe 0.1 compiler, VibeUI, ArtCraft 20-app suite, and 126 ELF64 apps) are complete and verified.

### 1. Modern Bare-Metal Hardware Support (UEFI, AHCI, NVMe, xHCI)

- **UEFI GOP 64-Bit Bootloader (`boot/uefi/`)**:
  - *Current state*: VibeOS boots via Legacy BIOS / CSM (`boot/boot.asm`, `boot/stage2.asm`, `boot/iso_boot.asm`) with VBE linear framebuffer and ATA PIO primary master.
  - *Next step*: Add an optional PE32+ `BOOTX64.EFI` bootloader on an ESP partition inside the hybrid ISO and installed disk, using UEFI Graphics Output Protocol (GOP) to populate the same `0x5000` `BootInfo` structure and exit boot services cleanly.
- **AHCI SATA & NVMe Block Drivers (`kernel/storage/`)**:
  - *Current state*: Legacy IDE ATA PIO (`ata_read_sectors` / `ata_write_sectors`) and ATAPI PIO CD-ROM (`kernel/installer.inc`).
  - *Next step*: Add a unified block device interface (`blk_read` / `blk_write` / `blk_flush`), PCI class `01:06:01` AHCI HBA DMA driver (command list + FIS + PRDT), and PCI class `01:08:02` NVMe submission/completion queue driver so bare-metal installs work on modern laptops/desktops without IDE emulation.
- **USB xHCI Host Controller & USB HID (`kernel/usb/`)**:
  - *Current state*: PS/2 keyboard/mouse + VMware absolute pointer.
  - *Next step*: Implement PCI xHCI ring management and USB HID boot-protocol keyboard/mouse + USB Mass Storage Bulk-Only Transport (BOT) so USB keyboards/mice and USB boot media work natively after BIOS handoff.

### 2. Remote Package & OS Update Repositories (`vpkg` / `sysupdate`)

- **Network Repository Sync & Signed Manifests**:
  - *Current state*: `vpkg` and `sysupdate` install and verify `.vpkg` packages and `.vku` kernel updates from local AppFS `/share/repo/` and `/home/user/` with IEEE CRC-32 + `VPKG` / `VKU1` format validation, plus automatic pre-update VibeBoot 2.0 snapshots.
  - *Next step*: Add `vpkg update` / `sysupdate fetch <url>` over the existing lwIP + BearSSL HTTPS stack (`kernel/net/http.c`, `kernel/net/tls.c`), plus Ed25519 signature verification over `index.txt`, `.vpkg`, and `.vku` payloads using pinned release public keys.
- **Delta & AppFS Partition Updates**:
  - *Current state*: `sysupdate` updates the kernel extents (`LBA 16..2047` + `LBA 4096..8190`) and preserves VibeFS/accounts/snapshots.
  - *Next step*: Add A/B AppFS staging or streaming AppFS updates so `/bin/*` and `/share/*` packages can also be upgraded atomically over the network.

### 3. SSH-2 & Networking Enhancements

- **Public-Key Authentication (`ssh-ed25519` / `ecdsa-sha2-nistp256`)**:
  - *Current state*: `kernel/net/sshd.c` implements SSH-2.0 (`curve25519-sha256`, `ecdsa-sha2-nistp256` host key, `aes128-ctr`, `hmac-sha2-256`) with password authentication against VibeOS local accounts and RFC 4254 interactive shell/exec channels.
  - *Next step*: Parse `/etc/authorized_keys` (or per-user `/home/user/.ssh/authorized_keys`) and verify `publickey` userauth signatures via BearSSL ECDSA / Curve25519/Ed25519, plus optional password-auth disable toggle in Settings → Net/SSH.
- **SFTP / SCP File Transfer & Multi-Session SSH**:
  - *Current state*: Single concurrent SSH session with shell/exec access to VibeFS, `/proc/*`, and `/bin/*`.
  - *Next step*: Add an `sftp` subsystem or `scp -t`/`-f` sink/source mode for direct host-to-guest binary file transfer, and support 2–4 concurrent SSH channels.
- **TLS 1.3 & Additional NIC Drivers**:
  - *Current state*: Intel E1000 PCI NIC + lwIP IPv4 + BearSSL TLS 1.2.
  - *Next step*: Add `virtio-net` and Realtek RTL8139/RTL8169/Intel I219 drivers for broader bare-metal Ethernet compatibility, plus IPv6 and TLS 1.3 support.

### 4. Native Git Network Transport

- **`git clone` / `git fetch` / `git push` Over HTTPS & SSH**:
  - *Current state*: `/bin/git` (`user/git.c`) and `/bin/vibegit` (`user/vibegit.c`) provide complete local version control (`init`, `status`, `add`, `commit`, `log`, `diff`, `branch`, `checkout`, `tag`, `reset`, `show`, `rm`, `config`, `ls-files`, `rev-parse`, `cat-file`, `hash-object`) with real SHA-1 object store, index, refs, and unified diffs.
  - *Next step*: Expose bounded TCP/TLS socket syscalls (or a kernel proxy service) to Ring-3 so `/bin/git` can speak Git Smart HTTP (`info/refs?service=git-upload-pack` / `git-receive-pack`) and Git-over-SSH pkt-line packfile protocols.

### 5. Filesystem, Process Model & SMP Scaling

- **VibeFS3 Dynamic Extent Allocator**:
  - *Current state*: VibeFS2 supports 64 nodes per account, 27-byte names, and atomic dual-bank 64 KiB max files (`FS_MAX_NODES = 64`, `FS_FILE_MAX = 65536`).
  - *Next step*: Design VibeFS3 with extent-based allocation, >64 KiB files (multi-MiB documents/media/git packfiles), >64 nodes, Unix/UTC timestamps, and an automatic one-way VibeFS2 -> VibeFS3 migration path preserving existing accounts.
- **Dynamic Ring-3 Process Table, IPC & Per-App Windows**:
  - *Current state*: Two isolated 64-bit Ring-3 slots (Terminal + Browser) sharing the 640×360 canvas and VibeUI opcodes (`10..17`), plus one 32-bit Ring-3 document job slot.
  - *Next step*: Replace fixed 62 MiB arenas with a dynamic 4 KiB physical page allocator, support multiple simultaneous GUI Ring-3 processes with dedicated VibeUI window handles, VirGL texture-backed canvas blitting (zero CPU copy), and bounded shared-memory/pipe IPC.
- **64-Bit Kernel / SMP Multi-Core Scheduler**:
  - *Current state*: 32-bit i386 kernel entering 64-bit long mode per Ring-3 slot on BSP CPU 0.
  - *Next step*: Parse ACPI MADT, bring up AP cores with LAPIC/IOAPIC timer preemption, and move kernel subsystems behind spinlocks for true multi-core execution.

### 6. Browser, Multimedia & Input Polish

- **Full Ladybird Multi-Process Web Engine**:
  - *Current state*: Freestanding `/bin/lady` worker integrates pinned Ladybird LibWeb HTML/CSS parser, LibURL, and LibJS parser with a bounded JS/DOM/CSS layout engine (`VBL1` display lists).
  - *Next step*: Expand LibJS runtime coverage, full CSS Grid/Flexbox/position layout, cookies/sessions, file uploads, and larger response buffers once VibeFS3 and dynamic Ring-3 memory land.
- **Audio & Media Codecs**:
  - *Current state*: 48 kHz 16-bit stereo Intel HDA with 6 named mixer buses, 4 concurrent WAV tracks, 16 DOOM SFX channels, 4-voice synth, and Ring-3 PCM ring (`VIBE_AUDIO`).
  - *Next step*: Add OGG/MP3/FLAC decoders in Ring-3, SoundFont (`.sf2`) wavetable MIDI synthesis, HDA input stream capture (microphone), and audio output device switching.
- **Internationalization & Multi-Monitor**:
  - *Current state*: Single display (up to 1920×1080), UTF-8 reader fonts for Browser/Help, US keyboard layout.
  - *Next step*: Full UTF-8 editing in Editor/Terminal, selectable keyboard layouts in Settings, multi-monitor VirGL/SVGA scanout, and VMware HGFS / VirtIO-FS host shared folders.

---

## Part 2 — Operations, Release & Recovery Runbook

### Safety Rules (Always Follow)

1. **Never run `make clean`** on a build directory containing user data, accounts, documents, snapshots, or DOOM saves. Always isolate experiments with `BUILD_DIR=build/<scratch-name>`.
2. **Always shut down running VMs cleanly** (VibeOS **F1 → Power → Shut down** or `shutdown` in Terminal) before rebuilding disks or packaging. `scripts/disk_access.py` blocks disk mutation while a VM lock is held.
3. **Never commit build outputs** (`build/`, `.img`, `.iso`, `.vmdk`, `.vmx`, `.wad`, `.zip`, `.log`).

---

### 1. Building Images & Packages

#### Standard Disk Image (Fast Local Build)
```sh
make -j8 BUILD_DIR=build/work image
```
Produces `build/work/vibeos.img`, `build/work/kernel.elf`, `build/work/kernel.bin`, `build/work/stage2.bin`, and `build/work/appdir/` (all 126 native ELF64 apps, 14 Nano Banana `.vwp` wallpapers, offline Help book `/share/help.vhb`, `/share/repo/` packages + `.vku` update, and `/share/agent/` docs).

#### Accelerated Ladybird + VMware Workstation Package (Release Build)
```sh
# One-time fetch of pinned Ladybird sources (if not already present)
make ladybird-source

# Build accelerated image (WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1)
make -j8 ladybird-image

# Verify kernel BSS headroom (< 0x00800000) and binary extent cap (<= 3,137,024 B)
size build/accelerated/kernel.elf
nm build/accelerated/kernel.elf | grep -E " (__bss_end|_end)$"
ls -l build/accelerated/kernel.bin build/accelerated/stage2.bin

# Build portable VMware Workstation + QEMU ZIP package (includes Freedoom)
make -j8 package-ladybird
```
Outputs:
- `build/accelerated/vibeos.img` + `build/accelerated/vibeos.vmdk` + `build/accelerated/vibeos.vmx`
- `build/accelerated/vibeos-desktop.zip` (portable clean disk + VMDK + VMX + Freedoom + matching sources)

---

### 2. Launching VibeOS

#### VMware Workstation (Primary Target)
```sh
# Ensure VMware NAT networking is running on Linux host (for Browser & SSH)
sudo systemctl start vmware-networks
ip -4 address show vmnet8

# Launch latest accelerated build in VMware Workstation GUI
make BUILD_DIR=build/accelerated run-workstation

# Or launch with the Codex COM2 AI serial bridge attached
make BUILD_DIR=build/accelerated run-codex
```
To SSH into a running VibeOS VM (default port `2222`, password = your VibeOS account password, or `vibeos` when no local account is configured):
```sh
ssh -p 2222 user@<guest-vmnet8-ip>
```
Check the guest IP inside VibeOS Terminal with `net` or `sshd status`.

#### QEMU (Standard VGA or VirGL 3D)
```sh
make run-ladybird               # QEMU x86-64 KVM + virtio-vga-gl + SDL OpenGL + HD Audio
make run-gl                     # Standard build with VirGL 3D
make run                        # Standard build with Bochs VGA + HD Audio
make run AUDIO_BACKEND=none     # Headless/silent audio
```

---

### 3. Generating the Hybrid Bare-Metal USB & VMware Installer ISO

The installer ISO (`vibeos-installer.iso`) is a **hybrid El Torito CD/DVD + BIOS USB MBR** image (`boot/iso_boot.asm`, `scripts/build-iso.py`) embedding the complete VibeOS disk image at `/VIBEOS/VIBEOS.IMG` and booting straight into Live Installer mode (`kernel/installer.inc` + `/bin/vibeinstall`).

#### Build the ISO
```sh
# Standard build ISO:
make -j8 BUILD_DIR=build/release iso
# -> build/release/vibeos-installer.iso

# Accelerated Ladybird build ISO:
make -j8 ladybird-image
python3 scripts/build-iso.py build/accelerated/vibeos-installer.iso \
  --build build/accelerated --image build/accelerated/vibeos.img
```

#### Verify the ISO Before Distribution (Automated QEMU Bare-Metal Install Test)
```sh
python3 scripts/test-iso-install.py build/accelerated/vibeos-installer.iso \
  --output build/qa-iso-install
```
This boots the ISO with a blank target hard drive, verifies Live ISO detection and AppFS mounting, performs a full sector-verified install, ejects the ISO, cold-boots the newly installed disk, and verifies persistence across reboot.

#### Install in VMware Workstation
1. Create a new VM: **Other → Other** (or **Other 64-bit**), **BIOS** firmware, **IDE** virtual hard disk (`>= 256 MiB`, recommended `512 MiB`–`2 GiB`), `512 MiB` RAM, **E1000** NIC (NAT), **HD Audio**.
2. Attach `vibeos-installer.iso` to the virtual CD/DVD drive (Connected at power on).
3. Power on -> select **Guided Install** (`/bin/vibeinstall`) or run `install list` and `install to 0` in Terminal -> wait for CRC verification -> disconnect ISO -> `reboot`.

#### Flash to a USB Stick for Bare-Metal x86-64 PCs
> **Hardware prerequisite**: Target PC must have Legacy BIOS / CSM enabled, an x86-64 CPU (SSE2 + NX), and a Primary IDE / IDE-emulated SATA controller (see Part 1 for future UEFI/AHCI/NVMe work).

```sh
# 1. Identify the exact USB block device (NEVER guess — verify model & size!)
lsblk -o NAME,SIZE,TRAN,MODEL,MOUNTPOINT

# 2. Unmount any mounted partitions on the target USB stick (example: /dev/sdX)
sudo umount /dev/sdX* 2>/dev/null || true

# 3. Write the hybrid ISO directly to the raw USB block device and sync
sudo dd if=build/accelerated/vibeos-installer.iso of=/dev/sdX bs=4M status=progress conv=fsync
sync
```
Boot the target PC from the USB stick via the BIOS boot menu (`F12` / `F8` / `Del`).

---

### 4. Managing Snapshots, Package Updates & Rollback

#### Creating & Verifying Snapshots Inside VibeOS
```text
snapshot list                    # Show all 3 rollback slots + active slot
snapshot create pre-upgrade      # Snapshot kernel + stage2 + metadata into next free slot
snapshot verify 0                # Verify IEEE CRC-32 checksum of slot 0
```

#### Updating Packages (`vpkg`) and Kernel (`sysupdate`)
Admin account required when local accounts exist (`account 0`).
```text
vpkg list                        # Installed + available /share/repo packages
vpkg install <pkg>               # Install verified .vpkg package
vpkg verify                      # Re-verify installed package manifests & checksums

sysupdate check                  # Inspect /share/repo/kernel-update.vku
sysupdate apply                  # Auto-snapshots current kernel, validates & stages VKU1
sysupdate confirm                # Commit update cleanly after rebooting into new kernel
```

#### Rolling Back from VibeBoot 2.0 Graphical Bootloader
1. Power on / reboot VibeOS.
2. During the VibeBoot 2.0 graphical splash countdown, press **`F2`** (or **`Down`** / **`Tab`**) to pause the timer and open the Snapshot & Boot Options menu, or press **`R`** for instant rollback to the previous good snapshot.
3. Choose the target snapshot slot (or Safe Mode / Video Mode) and press **`Enter`**.
4. VibeOS restores the selected kernel snapshot and boots cleanly without touching user accounts or `/home/user` files.

---

### 5. Complete QA Verification Matrix

Always pass an isolated `BUILD_DIR` when running builds for testing. Every script operates on a disposable disk copy and never mutates the source image.

```sh
# 1. Fast host unit & ABI checks (no QEMU)
make BUILD_DIR=build/qa test-unit test-native test-http test-virgl
python3 tests/test_disk_images.py --boot

# 2. Core OS, desktop, files, accounts, jobs, Help, ELF64, compilers, VibeUI
python3 scripts/test-os.py build/qa/vibeos.img
python3 scripts/test-desktop.py build/qa/vibeos.img
python3 scripts/test-files.py build/qa/vibeos.img
python3 scripts/test-login.py build/qa/vibeos.img
python3 scripts/test-jobs.py build/qa/vibeos.img
python3 scripts/test-help.py build/qa/vibeos.img
python3 scripts/test-user.py build/qa/vibeos.img
python3 scripts/test-canvas.py build/qa/vibeos.img
python3 scripts/test-vibecc.py build/qa/vibeos.img
python3 scripts/test-vibe.py build/qa/vibeos.img --output build/qa/out-vibe
python3 scripts/test-vibeui.py build/qa/vibeos.img --output build/qa/out-vibeui

# 3. Feature & subsystem suites
python3 scripts/test-ssh.py build/qa/vibeos.img --output build/qa/out-ssh
python3 scripts/test-themes-mixer-telemetry.py build/qa/vibeos.img --output build/qa/out-themes
python3 scripts/test-update-rollback.py --image build/qa/vibeos.img --output build/qa/out-update
python3 scripts/test-artcraft.py build/qa/vibeos.img --output build/qa/out-artcraft
python3 scripts/test-all-apps.py build/qa/vibeos.img --gui-sample --output build/qa/out-all-apps
python3 scripts/test-antigravity-suite.py build/qa/vibeos.img --output build/qa/out-ag

# 4. Graphics, audio, SVGA, DOOM & stress session
python3 scripts/test-svga.py build/qa/vibeos-doom.img
python3 scripts/test-audio.py build/qa/vibeos-doom.img
python3 scripts/test-graphics.py build/qa/vibeos-doom.img --output build/qa/out-graphics
python3 scripts/test-session.py build/qa/vibeos-doom.img

# 5. Accelerated Ladybird & VMware Workstation end-to-end check
make test-libweb test-libweb-dual test-browser-rich
python3 scripts/test-workstation-browser.py build/accelerated/vibeos-desktop.zip \
  --click --bench --codex-stub --canvas --vibe --output build/workstation-check/final
```

---

### 6. Emergency Disk & Account Recovery

- **Corrupted or locked account table**: Inspect or repair offline with `python3 scripts/account-repair.py <disk.img>` (always back up the image first).
- **VibeFS check inside VibeOS**: Open **Settings → Storage** or run `fsck` / `fsck repair` in Terminal.
- **Unbootable kernel after custom modification**: Boot into VibeBoot 2.0 (`F2` / `R`) to restore a previous snapshot, OR rebuild only the kernel/bootloaders without touching user data via `make BUILD_DIR=<dir> image` (never `make clean`).
- **Symptom playbooks**: See [`docs/TROUBLESHOOTING.md`](TROUBLESHOOTING.md) for exact failure signatures and fixes.
