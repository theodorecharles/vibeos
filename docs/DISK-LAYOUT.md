# VibeOS Disk & ISO Layout Specification

Authoritative sector-by-sector map of **`vibeos.img`** (IDE hard disk image) and **`vibeos-installer.iso`** (Hybrid El Torito CD/DVD + USB MBR installer image). Consult this table **before** allocating any new persistent on-disk feature so nothing ever collides with the kernel extents, VibeFS2, Local Accounts, DOOM IWAD, VibeBoot 2.0 Snapshots, `vpkg`, DOOM Saves, or AppFS.

All `vibeos.img` sectors are **512 bytes** and all LBA ranges below are **inclusive**.

---

## 1. Hard Disk Image (`vibeos.img`) Master Sector Map

Base disk size (`BASE_SIZE` in [`scripts/appfs.py`](../scripts/appfs.py)): **128 MiB** (`262,144` sectors = `134,217,728` bytes), followed immediately at LBA `262144` by the variable-length read-only **AppFS** volume (up to the ATA LBA28 ceiling of `2^28 - 1` sectors).

| LBA Range (inclusive) | Sectors | Byte Offset Range | Size | Magic / Format | Owner & Source | Test Coverage |
| --- | ---: | --- | ---: | --- | --- | --- |
| `0` | 1 | `0x00000000`–`0x000001FF` | 512 B | `0x55AA` at `+510` | Stage 1 BIOS EDD MBR loader ([`boot/boot.asm`](../boot/boot.asm)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `1`–`8` | 8 | `0x00000200`–`0x000011FF` | 4 KiB | `VBKSPAN1` at `+4072` | Stage 2 **VibeBoot 2.0** graphical boot manager & dual-extent loader ([`boot/stage2.asm`](../boot/stage2.asm)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py), [`scripts/test-update-rollback.py`](../scripts/test-update-rollback.py) |
| `9`–`15` | 7 | `0x00001200`–`0x00001FFF` | 3.5 KiB | Zero padding | Reserved stage 2 padding ([`scripts/build-image.py`](../scripts/build-image.py)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `16`–`2047` | 2,032 | `0x00002000`–`0x000FFFFF` | 1,016 KiB | Raw i386 binary | **Kernel Extent 1** (`KERNEL_LBA=16`, `HEAD_SECTORS=2032`; loaded at `0x00100000`) | [`tests/test_disk_images.py`](../tests/test_disk_images.py) (`--boot`) |
| `2048`–`2056` | 9 | `0x00100000`–`0x001011FF` | 4.5 KiB | `VIBEFS2\0` (`+8=2`) | **Account 0 (Admin)** VibeFS2 superblock (`2048`) + 8-sector node table (`2049..2056`, 64 × 64 B `FsEntry`) ([`kernel/kernel.c`](../kernel/kernel.c)) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `2057`–`2568` | 512 | `0x00101200`–`0x001411FF` | 256 KiB | Legacy 4 KiB slots | **Account 0** legacy file slots (`64 × 8` sec; migrated to CoW banks on write; `FS_DATA_LBA=2057`) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `2569`–`2599` | 31 | `0x00141200`–`0x00144FFF` | 15.5 KiB | Unallocated | Guard gap | — |
| `2600`–`2608` | 9 | `0x00145000`–`0x001461FF` | 4.5 KiB | `VIBEFS2\0` | **Account 1** VibeFS2 superblock (`2600`) + node table (`2601..2608`; `FS_EXTRA_LBA=2600`) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `2609`–`2617` | 9 | `0x00146200`–`0x001473FF` | 4.5 KiB | `VIBEFS2\0` | **Account 2** VibeFS2 superblock (`2609`) + node table (`2610..2617`) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `2618`–`3583` | 966 | `0x00147400`–`0x001BFFFF` | 483 KiB | Unallocated | Guard gap | — |
| `3584`–`3711` | 128 | `0x001C0000`–`0x001CFFFF` | 64 KiB | `VIBEACC\x01` / `VIBECMT\x01` | **Local Accounts Journal** (`ACCOUNT_FIRST_LBA=3584`, `ACCOUNT_SECTORS=128`): records at `3584+i` (`i=0..2`), commit markers at `3711-i`, intermediate sectors must stay zero ([`kernel/accounts.inc`](../kernel/accounts.inc)) | [`tests/test_accounts.py`](../tests/test_accounts.py), [`tests/test_account_repair.py`](../tests/test_account_repair.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `3712`–`4095` | 384 | `0x001D0000`–`0x001FFFFF` | 192 KiB | Unallocated | Guard gap before Kernel Extent 2 | [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `4096`–`8190` | 4,095 | `0x00200000`–`0x003FFDFF` | 2,047.5 KiB | Raw i386 binary | **Kernel Extent 2** (`TAIL_LBA=4096`, `TAIL_END=8191` exclusive). Combined max kernel = `6,127` sectors (`3,137,024` B). Released tail sectors zeroed on shrink. | [`tests/test_disk_images.py`](../tests/test_disk_images.py) (`--boot`) |
| `8191` | 1 | `0x003FFE00`–`0x003FFFFF` | 512 B | `VIBEWAD1` | **DOOM IWAD Metadata Header** (`DOOM_WAD_HEADER_LBA=8191`: magic, byte length, `lba=8192`, 32 B filename) ([`scripts/doom-assets.py`](../scripts/doom-assets.py)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py) |
| `8192`–`139263` | up to 131,072 | `0x00400000`–`0x043FFFFF` | up to 64 MiB | `IWAD` | **DOOM IWAD Payload** (`DOOM_WAD_DATA_LBA=8192`; `freedoom2.wad` is ~28 MiB; runtime & installer cap `MAX_WAD_SIZE = 64 MiB`) ([`kernel/doom/platform.h`](../kernel/doom/platform.h), [`scripts/doom-assets.py`](../scripts/doom-assets.py)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py), `make test-doom` |
| `139264`–`147455` | 8,192 | `0x04400000`–`0x047FFFFF` | 4 MiB | Unallocated | Guard gap between 64 MiB IWAD ceiling and Snapshots | — |
| `147456`–`147459` | 4 | `0x04800000`–`0x048007FF` | 2 KiB | `VBSNAP01` (LBA `147456`) | **VibeBoot 2.0 / Snapshot Metadata** (`SNAP_META_LBA=147456`, 1 sector + 3 pad sectors; IEEE CRC-32 at `+508`, 3 × 112 B slot descriptors at `+80`) ([`boot/stage2.asm`](../boot/stage2.asm)) | [`scripts/test-update-rollback.py`](../scripts/test-update-rollback.py) |
| `147460`–`166028` | 18,569 | `0x04800800`–`0x051119FF` | ~9.07 MiB | Kernel + config slots | **3 Bootable System Snapshot Slots** (`SNAP_SLOT0_LBA=147460` .. `SNAP_SLOT2_END=166028`; each slot holds up to `6,127` kernel sectors + config state; verified & booted directly by `stage2.asm`) | [`scripts/test-update-rollback.py`](../scripts/test-update-rollback.py) |
| `166029`–`167999` | 1,971 | `0x05111A00`–`0x05207FFF` | ~985.5 KiB | Unallocated | Guard gap between Snapshots and `vpkg` | — |
| `168000`–`168003` | 4 | `0x05208000`–`0x052087FF` | 2 KiB | `VPKGDB01` | **`vpkg` Package Database** (`VPKG_DB_LBA=168000`, `VPKG_DB_SECTORS=4`: header + 16 package records, IEEE CRC-32 verified) ([`kernel/vpkg.inc`](../kernel/vpkg.inc)) | [`tests/test-vpkg.c`](../tests/test-vpkg.c), [`scripts/test-update-rollback.py`](../scripts/test-update-rollback.py) |
| `168004`–`168007` | 4 | `0x05208800`–`0x05208FFF` | 2 KiB | Reserved | Reserved guard between `vpkg` DB and payload pool | [`kernel/vpkg.inc`](../kernel/vpkg.inc) |
| `168008`–`188415` | 20,408 | `0x05209000`–`0x05BFFFFF` | ~9.96 MiB | Contiguous ELF64 pool | **`vpkg` Package Binary Pool** (`VPKG_DATA_LBA=168008`, `VPKG_DATA_SECTORS=20408`; first-fit allocator for up to 16 packages, max 512 KiB each, AppFS `/bin` overlay) ([`kernel/vpkg.inc`](../kernel/vpkg.inc)) | [`tests/test-vpkg.c`](../tests/test-vpkg.c), [`scripts/test-update-rollback.py`](../scripts/test-update-rollback.py) |
| `188416`–`196607` | 8,192 | `0x05C00000`–`0x05FFFFFF` | 4 MiB | Unallocated | Guard gap before DOOM saves | — |
| `196608` | 1 | `0x06000000`–`0x060001FF` | 512 B | `VIBESAV1` | **DOOM Save/Config Superblock** (`DOOM_SAVE_LBA=196608`) ([`kernel/doom/runtime.c`](../kernel/doom/runtime.c)) | [`tests/test_disk_images.py`](../tests/test_disk_images.py), `make test-doom-save` |
| `196609`–`196610` | 2 | `0x06000200`–`0x060005FF` | 1 KiB | 16 × 64 B `SaveEntry` | **DOOM Save/Config Directory** (`SAVE_COUNT=16`) | [`scripts/test-doom-saves.py`](../scripts/test-doom-saves.py) |
| `196611`–`204802` | 8,192 | `0x06000600`–`0x064005FF` | 4 MiB | 16 × 256 KiB slots | **DOOM Save/Config Payloads** (`SAVE_SECTORS=512` per slot) | [`scripts/test-doom-saves.py`](../scripts/test-doom-saves.py) |
| `204803`–`212991` | 8,189 | `0x06400600`–`0x067FFFFF` | ~4 MiB | Unallocated | Guard gap before VibeFS2 user banks | — |
| `212992`–`229375` | 16,384 | `0x06800000`–`0x06FFFFFF` | 8 MiB | CoW Banks A & B | **Account 0 (Admin)** VibeFS2 file banks (`FS_BANK_LBA=212992`; Bank A `212992..221183`, Bank B `221184..229375`; 64 slots × 128 sec = 64 KiB/file) | [`tests/test_shell.py`](../tests/test_shell.py), [`scripts/test-files.py`](../scripts/test-files.py) |
| `229376`–`245759` | 16,384 | `0x07000000`–`0x077FFFFF` | 8 MiB | CoW Banks A & B | **Account 1 (User 2)** VibeFS2 file banks (Bank A `229376..237567`, Bank B `237568..245759`) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py), `make test-login` |
| `245760`–`262143` | 16,384 | `0x07800000`–`0x07FFFFFF` | 8 MiB | CoW Banks A & B | **Account 2 (User 3)** VibeFS2 file banks (Bank A `245760..253951`, Bank B `253952..262143`) | [`tests/test_shell.py`](../tests/test_shell.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py), `make test-login` |
| `262144`+ | Variable (`<= 2^28 - 1`) | `0x08000000`+ | Variable | `VIBEAPP1` | **AppFS Read-Only Volume** (`APPFS_LBA=262144`): 1-sector header (`262144`), sorted 256 B entry table (`262145+`, max 65,536 files), sector-aligned file payloads (`/bin/*`, `/share/help.vhb`, `/share/wallpapers/*.vwp`, `/share/fonts/reader.vf`, `/share/repo/*`, etc.), all IEEE CRC-32 verified ([`kernel/appfs.c`](../kernel/appfs.c), [`scripts/appfs.py`](../scripts/appfs.py)) | [`tests/test_appfs.py`](../tests/test_appfs.py), [`tests/test_disk_images.py`](../tests/test_disk_images.py), `appfsck` |

---

## 2. Key On-Disk Binary Record Formats

### Stage 2 Extent Trailer (`VBKSPAN1`, bytes `4072..4095` of `stage2.bin`)
Little-endian `<8sIIII` (24 bytes; verified by [`scripts/build-image.py`](../scripts/build-image.py)):
- `magic[8]` = `"VBKSPAN1"`, `count` = `KERNEL_SECTORS` (`1..6127`), `head` = `2032`, `tail` = `4096`, `end` = `8191`.

### VibeFS2 Node Record (`struct FsEntry`, 64 bytes packed, 8 per sector)
- `used` (`u8`), `type` (`u8`: `1`=file, `2`=dir), `parent` (`u16`), `name[28]` (max 27 chars + NUL, case-insensitive lookup), `size` (`u32`, `<= 65536`), `start_lba` (`u32`), `reserved[24]`.
- **Copy-on-write commit**: Writing a file targets the inactive bank (`Bank A` vs `Bank B`), flushes all data sectors, then atomically commits the single directory sector pointing `start_lba` to the new bank.

### Local Account Record (`struct AccountRecord`, 512 bytes, [`kernel/accounts.inc`](../kernel/accounts.inc))
- `magic[8]` (`"VIBEACC\x01"` for credential sector at `3584+i`, `"VIBECMT\x01"` for commit marker at `3711-i`), `sequence` (`1..3`), `rounds` (`600000`), `previous[32]` (SHA-256 chain to prior record), `name[24]`, `salt[32]`, `verifier[32]` (PBKDF2-HMAC-SHA256), `reserved[344]` (zero), `checksum[32]` (SHA-256 of bytes `0..479`).

### VibeBoot 2.0 Snapshot Metadata (`SNAP_META_LBA = 147456`, 512 bytes, [`boot/stage2.asm`](../boot/stage2.asm))
- `+0..+7`: Magic `"VBSNAP01"`; `+8`: version `1` (`u32`).
- `+12`: `active_kernel_sectors` (`u32`, honored iff LBA 16 CRC matches `+72`).
- `+20`: `show_menu` (`u32`, controlled by `snapshot menu on|off`).
- `+24`: `oneshot_slot` (`u32`, `1..3` for `snapshot boot <N>`, cleared after boot).
- `+28`: `pending_update` (`u32`, `1` after `sysupdate apply`, cleared by `sysupdate confirm`).
- `+32`: `boot_attempts` (`u32`, incremented by `stage2.asm`; `>= 2` triggers auto-rollback).
- `+36`: `rollback_slot` (`u32`, `1..3` pre-update safety slot).
- `+44`: persistent `boot_flags` (`bits 0..2`: Verbose/Safe/HiContrast).
- `+48`: active kernel label string; `+72`: LBA 16 CRC-32 (`u32`).
- `+80..+415`: 3 × 112-byte slot descriptors (`used`, `start_lba` in `147460..166028`, `kernel_sectors` in `1..6127`, CRCs, label at `+40`).
- `+508..+511`: IEEE CRC-32 over bytes `0..507`.

### `vpkg` Package Wire Header (`VPKG0001`, 256 bytes, [`kernel/vpkg.inc`](../kernel/vpkg.inc) & [`scripts/build-vpkg.py`](../scripts/build-vpkg.py))
- Little-endian `<8s24s16s16s32s96sII52sI`: `magic="VPKG0001"`, `name[24]`, `version[16]`, `category[16]`, `depends[32]`, `summary[96]`, `payload_bytes` (`64..524288`), `payload_crc32`, `reserved[52]` (zero), `header_crc32` (IEEE CRC-32 over bytes `0..251`), immediately followed by the static ELF64 executable payload.

### AppFS Volume (`VIBEAPP1`, LBA `262144+`, [`scripts/appfs.py`](../scripts/appfs.py))
- **Header (LBA `262144`, 512 B)**: `<8sIII488xI` — `"VIBEAPP1"`, `count` (`1..65536`), `end_lba` (must equal `disk_size / 512`), `directory_crc32`, `header_crc32`.
- **Entry (256 B, 2 per sector, strictly sorted lexicographically by ASCII path)**: `<240sIIII` — canonical `/`-prefixed NUL-padded path (`<= 239` B), `byte_length`, `start_lba`, `file_crc32`, `record_crc32`.

---

## 3. Hybrid Live & Bare-Metal Installer ISO (`vibeos-installer.iso`) Layout

Built by [`scripts/build-iso.py`](../scripts/build-iso.py) using [`boot/iso_boot.asm`](../boot/iso_boot.asm) and `xorriso -as mkisofs -iso-level 1 -R -J -no-emul-boot -boot-load-size 4 -boot-info-table`. Boots identically from **El Torito CD/DVD (2,048-byte sectors)** and **USB/HDD Hybrid MBR (512-byte sectors)**.

### ISO Physical & ISO-9660 Structure

| ISO Region / Offset | Block / Sector Size | Magic / Markers | Contents & Role |
| --- | --- | --- | --- |
| Bytes `0x0000`–`0x0FFF` (System Area, ISO LBA `0..1`, 512 B LBA `0..7`) | 4,096 B | `VIBEISO1` (`+0x40`), `'VIBE'` (`+0x1B8`), `0x55AA` (`+0x1FE`), `VST1` (`+0xFFC`) | **Hybrid USB/HDD MBR copy of `iso_boot.bin`**: El Torito Boot Info Table (`0x08..0x3F`) is **zeroed** (`bi_pvd == 0` unambiguously selects 512 B MBR boot). MBR Partition 1 at `0x1BE` is active (`0x80`), type `0x17` (isohybrid), `start_lba = 0`, `count = total_512B_sectors`. |
| ISO LBA `16` (`0x8000`) | 2,048 B | `\x01CD001` | ISO-9660 Primary Volume Descriptor (default volume ID `VIBEOS_INSTALL`). |
| ISO LBA `17` (`0x8800`) | 2,048 B | `\x00CD001\x01EL TORITO SPECIFICATION` | El Torito Boot Record Volume Descriptor pointing to `BOOT/BOOT.CAT`. |
| `BOOT/BOOT.CAT` | 2,048 B | `0x01`, `0x55AA` | El Torito Boot Catalog (No-Emulation, load size `4` × 512 B = 1 CD block). |
| `BOOT/ISO_BOOT.BIN` | 4,096 B (2 ISO blocks) | `bi_pvd = 16`, `VIBEISO1`, `VST1` | **El Torito CD/DVD copy of `iso_boot.bin`**: `bi_pvd != 0` selects 2,048 B CD boot; `VIBEISO1` holds exact 2,048 B ISO LBAs & IEEE CRC-32 of `VIBEOS/KERNEL.BIN` (and optional `VIBEOS/VIBEOS.IMG`), with recomputed `bi_csum`. |
| `VIBEOS/KERNEL.BIN` | Variable (`<= 7 MiB`) | IEEE CRC-32 verified pre-jump | Kernel binary loaded to `0x00100000` via `0x00010000` bounce buffer. |
| `VIBEOS/BOOT.BIN`, `VIBEOS/STAGE2.BIN` | 512 B, 4,096 B | `0x55AA`, `VBKSPAN1` | Disk-mode stage 1 & VibeBoot 2.0 bootloaders installed onto target ATA disks. |
| `VIBEOS/VIBEOS.IMG` (optional `--image`) | `<= 4 GiB` | Full VibeOS disk image | Embedded full disk payload; ISO LBA & size handed to kernel in `BOOTINFO+48/+52`. |
| `README.TXT` | ASCII text | Build/CRC/SHA-256 manifest | Generated verification summary. |

### Bare-Metal Target Disk Installation (`kernel/installer.inc`)
- Scans all 4 legacy IDE channels (`0x1F0/0x3F6` Pri Master/Slave, `0x170/0x376` Sec Master/Slave).
- Marks ATAPI CD/DVD drives read-only (`0x14/0xEB`, `0x69/0x96`) so optical install media can never be selected as a target.
- Requires target ATA disk `>= 132 MiB` (`INST_MIN_DISK_MIB = 132`) and streams MBR, Stage 2, Kernel Extents 1 & 2, fresh VibeFS2 + clean account journal, and AppFS, followed by IEEE CRC-32 readback verification.

---

## 4. Checklist Before Allocating Any New On-Disk Region

1. **Verify zero overlap** with every row in Section 1 — especially the 64 MiB IWAD ceiling (`8192..139263`), Snapshots (`147456..166028`), `vpkg` (`168000..188415`), DOOM Saves (`196608..204802`), VibeFS2 CoW banks (`212992..262143`), and AppFS (`262144+`).
2. **Never place persistent data inside `LBA 4096..8190`** (Kernel Extent 2) or `LBA 3584..3711` (Account journal expects unused sectors to stay zero).
3. **Include an 8-byte ASCII magic, version field, and IEEE CRC-32** covering all metadata so unformatted (all-zero) disks initialize cleanly and corrupt sectors fail safely.
4. **Update [`tests/test_disk_images.py`](../tests/test_disk_images.py)** with a preservation marker at the new LBA so future kernel/AppFS rebuilds are provably non-destructive.
