# VibeOS Live & Bare-Metal Installer ISO Guide

VibeOS builds a single **Hybrid ISO-9660 image** (`vibeos-installer.iso`) that boots identically from:

- **USB flash drives** on bare-metal PCs (Hybrid MBR at LBA 0, 512-byte sectors)
- **Optical CD/DVD media** and virtual CD-ROM drives in **VMware Workstation** or **QEMU** (El Torito No-Emulation, 2048-byte sectors)

The unified bootloader ([`boot/iso_boot.asm`](../boot/iso_boot.asm)) auto-detects the boot medium and sector size (`512` vs `2048` bytes) via BIOS `int 13h AH=48h` plus an ISO-9660 Primary Volume Descriptor (`\x01CD001`) verification probe, displays a VGA + COM1 serial boot menu, loads `VIBEOS/KERNEL.BIN` into extended memory at `0x100000`, verifies its IEEE CRC-32 checksum, sets up the E820 memory map (`0x6000`) and 32-bit XRGB8888 VBE framebuffer (`0x5000`), and hands off to the kernel.

---

## 1. Building the Installer ISO

### Host prerequisites

- `nasm` (assembles `boot/iso_boot.asm`)
- `xorriso` (builds the ISO-9660 + El Torito filesystem)
- `python3` (runs `scripts/build-iso.py`)

### Build with `make`

```sh
make iso
```

This builds `$(BUILD_DIR)/vibeos-installer.iso` (using `boot.bin`, `stage2.bin`, and `kernel.bin` from `$(BUILD_DIR)`).

### Build directly with `scripts/build-iso.py`

```sh
# Compact bootable Live/Installer ISO (~1.7 MiB, kernel + stage1/stage2 payload):
python3 scripts/build-iso.py build/vibeos-installer.iso --build build

# Full ISO bundling the complete vibeos.img disk payload under /VIBEOS/VIBEOS.IMG:
python3 scripts/build-iso.py build/vibeos-installer.iso --build build --image build/vibeos.img

# Optional tuning flags:
python3 scripts/build-iso.py build/vibeos-installer.iso \
  --build build \
  --video-width 1280 --video-height 800 \
  --timeout 5 \
  --volume-id VIBEOS_INSTALL
```

### ISO-9660 contents

| Path on ISO | Purpose |
| --- | --- |
| `/BOOT/ISO_BOOT.BIN` | 4096-byte hybrid El Torito + MBR BIOS bootloader (`VIBEISO1` header) |
| `/BOOT/BOOT.CAT` | El Torito Boot Catalog (No-Emulation, load size 4) |
| `/VIBEOS/KERNEL.BIN` | VibeOS 32-bit kernel + 64-bit Ring-3 ELF64 host |
| `/VIBEOS/BOOT.BIN` | Target hard-disk stage-1 MBR boot sector (512 bytes) |
| `/VIBEOS/STAGE2.BIN` | Target hard-disk stage-2 loader (4096 bytes) |
| `/VIBEOS/VIBEOS.IMG` | Full VibeOS disk image payload (included when `--image` is passed) |
| `/README.TXT` | Plain-text manifest with kernel size, CRC-32, SHA-256, and quick commands |

`scripts/build-iso.py` validates the Hybrid MBR (`0x55AA` + active type `0x17` partition starting at LBA 0), the El Torito Boot Catalog checksum, the Boot Info Table checksum, and the embedded kernel's CRC-32 before atomically replacing the output file.

---

## 2. Writing to a USB Stick (Bare-Metal PC)

> **Warning:** Writing raw image bytes to a USB block device erases all data on that drive. Double-check the target device path before running `dd`.

### Linux

1. Plug in your USB stick and identify its whole-disk device (for example `/dev/sdb`, **not** `/dev/sdb1`):

   ```sh
   lsblk -o NAME,SIZE,MODEL,TRAN,MOUNTPOINT
   ```

2. Unmount any auto-mounted partitions on that stick:

   ```sh
   sudo umount /dev/sdX* 2>/dev/null || true
   ```

3. Write the hybrid ISO directly to the raw block device:

   ```sh
   sudo dd if=build/vibeos-installer.iso of=/dev/sdX bs=4M status=progress oflag=sync
   sync
   ```

4. Safely eject before unplugging (`sudo eject /dev/sdX`).

### macOS

1. Identify the USB disk (`diskN`):

   ```sh
   diskutil list
   ```

2. Unmount (do not eject) the disk:

   ```sh
   diskutil unmountDisk /dev/diskN
   ```

3. Write using the raw device (`/dev/rdiskN` is significantly faster):

   ```sh
   sudo dd if=build/vibeos-installer.iso of=/dev/rdiskN bs=4m
   diskutil eject /dev/diskN
   ```

### Windows

- **balenaEtcher (recommended):** Select `vibeos-installer.iso`, choose your USB drive, and click **Flash**. Etcher writes the hybrid MBR and ISO sectors verbatim.
- **Rufus:** Select `vibeos-installer.iso` and your USB drive, click **START**, and when prompted choose **"Write in DD Image mode"** (do **not** choose ISO/FAT32 extraction mode, which strips VibeOS's hybrid MBR bootloader).

---

## 3. Booting & Installing in VMware Workstation

1. Create a new Virtual Machine (or open an existing VibeOS VM):
   - **Guest OS:** `Other` -> `Other 64-bit` (`guestOS = "other-64"`)
   - **Firmware:** **Legacy BIOS** (`firmware = "bios"`, **not** UEFI)
   - **Memory:** `512 MB` (or higher; 512 MiB+ enables full ELF64 userland + DOOM memory regions)
   - **Hard Disk:** **IDE** (`ide0:0`, recommended at least `256 MB` / `512 MB` preallocated or growable)
   - **CD/DVD:** IDE (`ide1:0`), connected at power-on, pointing to `vibeos-installer.iso`
2. Power on the VM:
   - If the virtual hard disk is blank, VMware BIOS automatically boots from the attached El Torito CD-ROM.
   - If an OS is already on the disk, press **Esc** at the VMware splash screen to open the Boot Menu and choose **CD-ROM Drive**.
3. At the **VibeOS Live & Bare-Metal Installer** prompt, select `[1] Install VibeOS to Hard Disk` (or wait for the countdown).
4. Once installation completes, shut down, disconnect `vibeos-installer.iso` from the virtual CD/DVD drive, and power on from the IDE hard disk.

---

## 4. Testing Locally in QEMU

### Boot as El Torito CD/DVD (`-cdrom`, 2048-byte sectors)

```sh
qemu-system-x86_64 -m 512 -cdrom build/vibeos-installer.iso -serial stdio
```

### Boot as USB/HDD Hybrid MBR (`-drive if=ide`, 512-byte sectors)

```sh
qemu-system-x86_64 -m 512 -drive file=build/vibeos-installer.iso,format=raw,if=ide -serial stdio
```

### Boot as an emulated xHCI USB Mass-Storage Stick

```sh
qemu-system-x86_64 -m 512 \
  -device qemu-xhci \
  -device usb-storage,drive=usb0,bootindex=1 \
  -drive id=usb0,file=build/vibeos-installer.iso,format=raw,if=none \
  -serial stdio
```

### Boot Installer CD-ROM alongside a target IDE hard disk

```sh
qemu-system-x86_64 -m 512 \
  -cdrom build/vibeos-installer.iso \
  -drive file=build/vibeos.img,format=raw,if=ide \
  -boot d \
  -serial stdio
```

---

## 5. Boot Menu Modes & `BOOTINFO` Contract

At boot, `iso_boot.bin` displays the **VibeOS Live & Bare-Metal Installer** menu on both the VGA console (80x25 text mode) and COM1 serial (`115200 8N1`). Use **Up/Down**, keys **1–3**, **Space** (pause timer), and **Enter** to boot:

| Option | Mode | `BOOTINFO + 32` (`boot_flags`) | VBE Preference |
| --- | --- | --- | --- |
| `[1]` (default) | **Install VibeOS to Hard Disk** | `0x08` (`BOOT_FLAG_INSTALLER`) | `1280x800` -> `1280x720` -> `1024x768` -> `800x600` -> `640x480` -> VGA |
| `[2]` | **Try VibeOS Live** | `0x04` (`BOOT_FLAG_LIVE`) | `1280x800` -> `1280x720` -> `1024x768` -> `800x600` -> `640x480` -> VGA |
| `[3]` | **Safe Mode Installer** | `0x09` (`BOOT_FLAG_INSTALLER \| BOOT_FLAG_SAFE`) | `1024x768` -> `800x600` -> `640x480` -> VGA |

### Extended `BOOTINFO` layout at physical `0x5000`

| Offset | Type | Field | Description |
| --- | --- | --- | --- |
| `+0`..`+24` | `u32[7]` | Standard `BootInfo` | `magic` (`VBE1`/`VGA1`), `framebuffer`, `pitch`, `width`, `height`, `bpp`, `memory_map_count` (`0x6000`) |
| `+28` | `u32` | `boot_drive` | Zero-extended BIOS `DL` drive number (`0xE0` CD-ROM, `0x80` USB/HDD) |
| `+32` | `u32` | `boot_flags` | Mode bitmask (`0x08` Installer, `0x04` Live, `0x01` Safe Mode) |
| `+36` | `u32` | `iso_magic` | `0x4F534956` (`'VISO'`) indicating hybrid ISO boot |
| `+40` | `u32` | `iso_sector_size` | Verified BIOS sector size (`2048` or `512`) |
| `+44` | `u32` | `kernel_bytes` | Exact byte size of `VIBEOS/KERNEL.BIN` loaded at `0x100000` |
| `+48` | `u32` | `img_iso_lba` | 2048-byte ISO LBA of `VIBEOS/VIBEOS.IMG` (or `0` if omitted) |
| `+52` | `u32` | `img_bytes` | Byte size of `VIBEOS/VIBEOS.IMG` (or `0` if omitted) |

---

## 6. Bare-Metal BIOS / UEFI-CSM Requirements & Troubleshooting

- **Legacy BIOS / UEFI CSM required:** VibeOS boots through 16-bit BIOS services (`int 13h` EDD, `int 15h` E820, `int 10h` VBE 2.0/3.0). On UEFI motherboards, enter firmware setup and enable **CSM / Legacy Boot** and disable **Secure Boot**.
- **USB boot visibility:** Because the Hybrid MBR marks Partition 1 active (`0x80`) with a non-zero NT disk signature (`VIBE`), ThinkPad, Dell, HP, and generic desktop BIOSes recognize the USB stick as a legacy bootable USB-HDD in the one-time boot menu (typically **F12**, **F8**, **F11**, or **Esc**).
- **Graphics issues on older monitors or GPUs:** Choose **`[3] Safe Mode Installer`** to bypass widescreen VBE modes and start at `1024x768x32` (falling back through `800x600`, `640x480`, and VGA `320x200x8`).
- **Storage controller mode:** VibeOS's kernel storage driver uses legacy IDE/ATA PIO (`0x1F0`). On bare-metal PCs whose BIOS offers SATA controller modes, select **IDE / Legacy / Compatibility** mode if AHCI-only mode does not expose primary ATA channels.
- **CRC-32 mismatch error at boot:** `iso_boot.bin` checks the loaded kernel in extended memory against the IEEE CRC-32 stamped at build time. If a mismatch is reported, re-flash the USB stick with `oflag=sync` (or re-burn optical media at lower speed) and verify the image checksum against `/README.TXT`.
