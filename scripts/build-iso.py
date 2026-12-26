#!/usr/bin/env python3
"""Build a hybrid bootable VibeOS Live & Bare-Metal Installer ISO-9660 image.

Supports BOTH:
  - El Torito No-Emulation CD/DVD boot (VMware Workstation, QEMU -cdrom, optical media)
  - Hybrid USB/HDD MBR boot (bare-metal USB sticks via dd/Rufus/Etcher, QEMU -drive)

CLI:
  python3 scripts/build-iso.py <output.iso> --build <BUILD_DIR> [--image <vibeos.img>]
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

SECTOR_512 = 512
ISO_BLOCK = 2048
ISO_BOOT_SECTORS = 8
ISO_BOOT_BYTES = ISO_BOOT_SECTORS * SECTOR_512
BOOT_FLAG_INSTALLER = 0x08
KERNEL_MAX_BYTES = 0x00700000

# Matches boot/iso_boot.asm offsets 0x40..0x7F (64 bytes).
VIBEISO_HDR_OFFSET = 0x40
VIBEISO_HDR = struct.Struct('<8sIIIIIHHIIII16s')
assert VIBEISO_HDR.size == 64

# El Torito Boot Info Table at offsets 0x08..0x3F (56 bytes).
BOOT_INFO_TABLE = struct.Struct('<IIII')  # bi_pvd, bi_file, bi_length, bi_csum

# MBR Partition Entry (16 bytes) at offset 0x1BE.
MBR_PART_ENTRY = struct.Struct('<B3sB3sII')


def read_video_cfg(build_dir: Path) -> tuple[int, int]:
    cfg = build_dir / 'video.cfg'
    if cfg.is_file():
        parts = cfg.read_text(encoding='ascii', errors='ignore').split()
        if len(parts) >= 2 and parts[0].isdigit() and parts[1].isdigit():
            w, h = int(parts[0]), int(parts[1])
            if 320 <= w <= 1920 and 200 <= h <= 1080:
                return w, h
    return 1280, 800


def assemble_iso_boot(boot_asm: Path, video_w: int, video_h: int, out_path: Path) -> bytes:
    nasm = shutil.which('nasm')
    if not nasm:
        raise RuntimeError('nasm not found in PATH (required to assemble boot/iso_boot.asm)')
    cmd = [
        nasm, '-f', 'bin',
        '-D', f'VIDEO_WIDTH={video_w}',
        '-D', f'VIDEO_HEIGHT={video_h}',
        str(boot_asm),
        '-o', str(out_path),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f'nasm failed assembling {boot_asm}:\n{res.stderr.strip()}')
    data = out_path.read_bytes()
    validate_iso_boot_blob(data)
    return data


def validate_iso_boot_blob(data: bytes) -> None:
    if len(data) != ISO_BOOT_BYTES:
        raise RuntimeError(f'iso_boot.bin must be {ISO_BOOT_BYTES} bytes, got {len(data)}')
    if data[510:512] != b'\x55\xaa':
        raise RuntimeError('iso_boot.bin missing 0x55AA MBR signature at offset 510')
    if data[VIBEISO_HDR_OFFSET:VIBEISO_HDR_OFFSET + 8] != b'VIBEISO1':
        raise RuntimeError('iso_boot.bin missing VIBEISO1 header at offset 0x40')
    if data[-4:] != b'VST1':
        raise RuntimeError('iso_boot.bin missing VST1 tail marker at offset 0xFFC')


def encode_chs(lba: int, heads: int = 255, spt: int = 63) -> bytes:
    max_chs_lba = 1023 * heads * spt + (heads - 1) * spt + (spt - 1)
    if lba >= max_chs_lba:
        return bytes((0xFE, 0xFF, 0xFF))
    cyl = lba // (heads * spt)
    rem = lba % (heads * spt)
    head = rem // spt
    sec = (rem % spt) + 1
    return bytes((head & 0xFF, ((cyl >> 2) & 0xC0) | (sec & 0x3F), cyl & 0xFF))


def compute_boot_info_csum(boot_img: bytes) -> int:
    if (len(boot_img) - 64) % 4 != 0:
        raise RuntimeError('iso_boot.bin length must be 4-byte aligned')
    count = (len(boot_img) - 64) // 4
    words = struct.unpack_from(f'<{count}I', boot_img, 64)
    return sum(words) & 0xFFFFFFFF


def parse_iso_directory(iso_file, dir_lba: int, dir_size: int) -> dict[str, tuple[int, int, bool]]:
    """Return {UPPER_NAME: (lba, size, is_dir)} for an ISO-9660 directory extent."""
    iso_file.seek(dir_lba * ISO_BLOCK)
    raw = iso_file.read(dir_size)
    entries: dict[str, tuple[int, int, bool]] = {}
    pos = 0
    while pos < len(raw):
        rec_len = raw[pos]
        if rec_len == 0:
            # Zero padding until next 2048-byte ISO sector boundary.
            next_block = ((pos // ISO_BLOCK) + 1) * ISO_BLOCK
            if next_block <= pos:
                break
            pos = next_block
            continue
        if pos + rec_len > len(raw) or rec_len < 34:
            raise RuntimeError(f'Malformed ISO-9660 directory record at offset {pos}')
        extent_lba = struct.unpack_from('<I', raw, pos + 2)[0]
        data_len = struct.unpack_from('<I', raw, pos + 10)[0]
        flags = raw[pos + 25]
        name_len = raw[pos + 32]
        raw_name = raw[pos + 33:pos + 33 + name_len]
        if raw_name not in (b'\x00', b'\x01'):
            name = raw_name.decode('ascii', errors='replace').split(';')[0].upper()
            entries[name] = (extent_lba, data_len, bool(flags & 0x02))
        pos += rec_len
    return entries


def resolve_iso_path(iso_file, root_lba: int, root_size: int, rel_path: str) -> tuple[int, int]:
    parts = [p.upper() for p in rel_path.strip('/').split('/') if p]
    cur_lba, cur_size = root_lba, root_size
    for idx, part in enumerate(parts):
        entries = parse_iso_directory(iso_file, cur_lba, cur_size)
        if part not in entries:
            raise RuntimeError(f'ISO-9660 entry not found: {rel_path} (missing {part})')
        lba, size, is_dir = entries[part]
        if idx < len(parts) - 1:
            if not is_dir:
                raise RuntimeError(f'ISO-9660 path component is not a directory: {part}')
            cur_lba, cur_size = lba, size
        else:
            if is_dir:
                raise RuntimeError(f'ISO-9660 entry is unexpectedly a directory: {rel_path}')
            return lba, size
    raise RuntimeError(f'Empty ISO-9660 path: {rel_path}')


def verify_eltorito_catalog(iso_file, expected_boot_lba: int) -> int:
    iso_file.seek(17 * ISO_BLOCK)
    br = iso_file.read(ISO_BLOCK)
    if br[0:7] != b'\x00CD001\x01' or not br[7:30].startswith(b'EL TORITO SPECIFICATION'):
        raise RuntimeError('Missing El Torito Boot Record Volume Descriptor at LBA 17')
    cat_lba = struct.unpack_from('<I', br, 71)[0]
    iso_file.seek(cat_lba * ISO_BLOCK)
    cat = iso_file.read(ISO_BLOCK)

    # Validation Entry (bytes 0..31)
    if cat[0] != 0x01 or cat[30:32] != b'\x55\xaa':
        raise RuntimeError('Invalid El Torito Boot Catalog validation entry')
    words = struct.unpack_from('<16H', cat, 0)
    if (sum(words) & 0xFFFF) != 0:
        raise RuntimeError('El Torito Boot Catalog validation checksum failed')

    # Initial/Default Entry (bytes 32..63)
    boot_ind, media_type, load_seg, sys_type, _, sec_count, load_rba = struct.unpack_from(
        '<BBHBBHI', cat, 32
    )
    if boot_ind != 0x88:
        raise RuntimeError(f'El Torito default entry not bootable (0x{boot_ind:02x})')
    if media_type != 0x00:
        raise RuntimeError(f'El Torito media type expected No-Emulation (0x00), got 0x{media_type:02x}')
    if sec_count != 4:
        raise RuntimeError(f'El Torito load sector count expected 4, got {sec_count}')
    if load_rba != expected_boot_lba:
        raise RuntimeError(f'El Torito load RBA {load_rba} != BOOT/ISO_BOOT.BIN LBA {expected_boot_lba}')
    return cat_lba


def build_readme_text(
    volume_id: str,
    kernel_size: int,
    kernel_crc32: int,
    kernel_sha256: str,
    video_w: int,
    video_h: int,
    has_image: bool,
    img_size: int,
) -> str:
    lines = [
        '========================================================================',
        '  VibeOS Hybrid Bootable Live & Bare-Metal Installer ISO',
        '========================================================================',
        '',
        f'Volume ID        : {volume_id}',
        f'Kernel Size      : {kernel_size:,} bytes ({(kernel_size + 1023) // 1024} KiB)',
        f'Kernel CRC-32    : 0x{kernel_crc32:08X}',
        f'Kernel SHA-256   : {kernel_sha256}',
        f'Default Display  : {video_w}x{video_h}x32 (VBE XRGB8888)',
        f'Embedded Disk Img: {"YES (" + f"{img_size:,} bytes)" if has_image else "NO (kernel + stage1/2 payload)"}',
        '',
        'BOOT MODES (displayed at BIOS boot prompt):',
        '  [1] Install VibeOS to Hard Disk  (BOOTINFO+32 = 0x08, Installer Mode)',
        '  [2] Try VibeOS Live              (BOOTINFO+32 = 0x04, Live Mode)',
        '  [3] Safe Mode Installer          (BOOTINFO+32 = 0x09, 1024x768 Safe Mode)',
        '',
        'FILES ON THIS ISO:',
        '  /BOOT/ISO_BOOT.BIN  - Hybrid El Torito + USB MBR BIOS bootloader',
        '  /BOOT/BOOT.CAT      - El Torito Boot Catalog',
        '  /VIBEOS/KERNEL.BIN  - VibeOS 32-bit kernel + 64-bit Ring-3 ELF64 host',
        '  /VIBEOS/BOOT.BIN    - Hard-disk stage 1 MBR boot sector (512 bytes)',
        '  /VIBEOS/STAGE2.BIN  - Hard-disk stage 2 loader (4096 bytes)',
    ]
    if has_image:
        lines.append('  /VIBEOS/VIBEOS.IMG  - Full VibeOS disk image payload')
    lines += [
        '',
        'WRITE TO USB STICK (Linux / bare-metal PC):',
        '  sudo dd if=vibeos-installer.iso of=/dev/sdX bs=4M status=progress oflag=sync',
        '  (Replace /dev/sdX with your USB block device; requires BIOS / UEFI CSM)',
        '',
        'BOOT IN VMWARE WORKSTATION:',
        '  Attach vibeos-installer.iso to IDE CD/DVD (legacy BIOS firmware),',
        '  ensure CD-ROM is enabled at power-on, and boot from CD-ROM.',
        '',
        'TEST IN QEMU:',
        '  CD-ROM mode : qemu-system-x86_64 -m 512 -cdrom vibeos-installer.iso -serial stdio',
        '  USB/HDD mode: qemu-system-x86_64 -m 512 -drive file=vibeos-installer.iso,format=raw,if=ide -serial stdio',
        '',
    ]
    return '\r\n'.join(lines)


def build_hybrid_iso(
    output_iso: Path,
    build_dir: Path,
    boot_asm: Path,
    iso_boot_override: Path | None,
    image_path: Path | None,
    video_w: int,
    video_h: int,
    timeout_sec: int,
    volume_id: str,
) -> None:
    xorriso = shutil.which('xorriso')
    if not xorriso:
        raise RuntimeError('xorriso not found in PATH (install xorriso to build ISO images)')

    kernel_path = build_dir / 'kernel.bin'
    boot_bin_path = build_dir / 'boot.bin'
    stage2_bin_path = build_dir / 'stage2.bin'

    if not kernel_path.is_file():
        raise RuntimeError(f'Missing kernel binary: {kernel_path}')
    kernel_data = kernel_path.read_bytes()
    if not (0 < len(kernel_data) <= KERNEL_MAX_BYTES):
        raise RuntimeError(f'kernel.bin size {len(kernel_data)} out of range (1..{KERNEL_MAX_BYTES})')
    kernel_crc32 = zlib.crc32(kernel_data) & 0xFFFFFFFF
    kernel_sha256 = hashlib.sha256(kernel_data).hexdigest()

    if not boot_bin_path.is_file():
        raise RuntimeError(f'Missing disk stage1 binary: {boot_bin_path}')
    if not stage2_bin_path.is_file():
        raise RuntimeError(f'Missing disk stage2 binary: {stage2_bin_path}')

    if image_path is not None and not image_path.is_file():
        raise RuntimeError(f'Missing disk image specified by --image: {image_path}')
    img_size = image_path.stat().st_size if image_path is not None else 0
    if img_size > 0xFFFFFFFF:
        raise RuntimeError(f'Embedded disk image exceeds 4 GiB ISO-9660 Level 1 limit: {img_size}')

    output_iso.parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix='vibeos-iso-') as tmp_root_str:
        tmp_root = Path(tmp_root_str)
        staging = tmp_root / 'root'
        (staging / 'boot').mkdir(parents=True)
        (staging / 'vibeos').mkdir(parents=True)

        # 1) Obtain iso_boot.bin (reuse prebuilt if specified, else assemble boot/iso_boot.asm).
        if iso_boot_override is not None:
            iso_boot_raw = iso_boot_override.read_bytes()
            validate_iso_boot_blob(iso_boot_raw)
        else:
            iso_boot_raw = assemble_iso_boot(boot_asm, video_w, video_h, tmp_root / 'iso_boot.bin')

        # Pre-stamp non-LBA fields before xorriso builds the ISO.
        staged_boot = bytearray(iso_boot_raw)
        VIBEISO_HDR.pack_into(
            staged_boot,
            VIBEISO_HDR_OFFSET,
            b'VIBEISO1',
            0,  # kernel_iso_lba (patched after xorriso)
            len(kernel_data),
            kernel_crc32,
            0,  # boot_iso_lba (patched after xorriso)
            ISO_BOOT_SECTORS,
            video_w,
            video_h,
            BOOT_FLAG_INSTALLER,
            0,  # img_iso_lba (patched after xorriso)
            img_size,
            timeout_sec,
            b'\x00' * 16,
        )
        (staging / 'boot' / 'iso_boot.bin').write_bytes(staged_boot)

        # 2) Stage payload files.
        shutil.copyfile(kernel_path, staging / 'vibeos' / 'kernel.bin')
        shutil.copyfile(boot_bin_path, staging / 'vibeos' / 'boot.bin')
        shutil.copyfile(stage2_bin_path, staging / 'vibeos' / 'stage2.bin')
        if image_path is not None:
            shutil.copyfile(image_path, staging / 'vibeos' / 'vibeos.img')

        readme = build_readme_text(
            volume_id=volume_id,
            kernel_size=len(kernel_data),
            kernel_crc32=kernel_crc32,
            kernel_sha256=kernel_sha256,
            video_w=video_w,
            video_h=video_h,
            has_image=(image_path is not None),
            img_size=img_size,
        )
        (staging / 'readme.txt').write_text(readme, encoding='ascii')

        # 3) Create ISO-9660 + El Torito No-Emulation image via xorriso.
        with tempfile.NamedTemporaryFile(
            dir=output_iso.parent, prefix=output_iso.name + '.', suffix='.tmp', delete=False
        ) as tf:
            tmp_iso = Path(tf.name)
        try:
            tmp_iso.unlink(missing_ok=True)
            cmd = [
                xorriso,
                '-as', 'mkisofs',
                '-quiet',
                '-V', volume_id,
                '-iso-level', '1',
                '-R', '-J',
                '-b', 'boot/iso_boot.bin',
                '-c', 'boot/boot.cat',
                '-no-emul-boot',
                '-boot-load-size', '4',
                '-boot-info-table',
                '-o', str(tmp_iso),
                str(staging),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode != 0:
                raise RuntimeError(f'xorriso failed:\n{res.stderr.strip() or res.stdout.strip()}')

            # 4) Parse ISO-9660 layout, verify El Torito, stamp LBAs & install Hybrid MBR.
            with tmp_iso.open('r+b') as f:
                iso_size = f.seek(0, os.SEEK_END)
                if iso_size % ISO_BLOCK != 0:
                    pad = ISO_BLOCK - (iso_size % ISO_BLOCK)
                    f.write(b'\x00' * pad)
                    iso_size += pad

                f.seek(16 * ISO_BLOCK)
                pvd = f.read(ISO_BLOCK)
                if pvd[0:6] != b'\x01CD001':
                    raise RuntimeError('ISO-9660 Primary Volume Descriptor missing at LBA 16')
                root_lba = struct.unpack_from('<I', pvd, 156 + 2)[0]
                root_size = struct.unpack_from('<I', pvd, 156 + 10)[0]

                iso_boot_lba, iso_boot_size = resolve_iso_path(f, root_lba, root_size, 'BOOT/ISO_BOOT.BIN')
                kernel_lba, kernel_iso_size = resolve_iso_path(f, root_lba, root_size, 'VIBEOS/KERNEL.BIN')
                resolve_iso_path(f, root_lba, root_size, 'VIBEOS/BOOT.BIN')
                resolve_iso_path(f, root_lba, root_size, 'VIBEOS/STAGE2.BIN')
                resolve_iso_path(f, root_lba, root_size, 'README.TXT')
                img_lba = 0
                if image_path is not None:
                    img_lba, img_iso_size = resolve_iso_path(f, root_lba, root_size, 'VIBEOS/VIBEOS.IMG')
                    if img_iso_size != img_size:
                        raise RuntimeError(f'VIBEOS/VIBEOS.IMG size mismatch: {img_iso_size} != {img_size}')

                if iso_boot_size != ISO_BOOT_BYTES:
                    raise RuntimeError(f'BOOT/ISO_BOOT.BIN size mismatch: {iso_boot_size} != {ISO_BOOT_BYTES}')
                if kernel_iso_size != len(kernel_data):
                    raise RuntimeError(f'VIBEOS/KERNEL.BIN size mismatch: {kernel_iso_size} != {len(kernel_data)}')

                boot_cat_lba = verify_eltorito_catalog(f, iso_boot_lba)

                # Read xorriso-patched BOOT/ISO_BOOT.BIN and validate Boot Info Table.
                f.seek(iso_boot_lba * ISO_BLOCK)
                cd_boot = bytearray(f.read(ISO_BOOT_BYTES))
                bi_pvd, bi_file, bi_length, orig_csum = BOOT_INFO_TABLE.unpack_from(cd_boot, 8)
                if bi_pvd != 16 or bi_file != iso_boot_lba or bi_length != ISO_BOOT_BYTES:
                    raise RuntimeError(
                        f'Unexpected xorriso Boot Info Table: pvd={bi_pvd} file={bi_file} len={bi_length}'
                    )
                if orig_csum != compute_boot_info_csum(cd_boot):
                    raise RuntimeError('Boot Info Table checksum formula mismatch against xorriso')

                # Stamp exact LBAs into VIBEISO1 header and recompute bi_csum.
                VIBEISO_HDR.pack_into(
                    cd_boot,
                    VIBEISO_HDR_OFFSET,
                    b'VIBEISO1',
                    kernel_lba,
                    len(kernel_data),
                    kernel_crc32,
                    iso_boot_lba,
                    ISO_BOOT_SECTORS,
                    video_w,
                    video_h,
                    BOOT_FLAG_INSTALLER,
                    img_lba,
                    img_size,
                    timeout_sec,
                    b'\x00' * 16,
                )
                new_csum = compute_boot_info_csum(cd_boot)
                struct.pack_into('<I', cd_boot, 20, new_csum)
                f.seek(iso_boot_lba * ISO_BLOCK)
                f.write(cd_boot)

                # Build Hybrid USB/HDD MBR copy in ISO System Area (bytes 0..4095).
                # Zero Boot Info Table (bi_pvd == 0) so iso_boot.asm unambiguously detects MBR boot.
                mbr_boot = bytearray(cd_boot)
                mbr_boot[8:64] = b'\x00' * 56
                total_sectors_512 = iso_size // SECTOR_512
                if total_sectors_512 > 0xFFFFFFFF:
                    raise RuntimeError('ISO image exceeds 2 TiB MBR LBA limit')
                mbr_boot[446:510] = b'\x00' * 64
                MBR_PART_ENTRY.pack_into(
                    mbr_boot,
                    446,
                    0x80,                                  # Active/Bootable
                    encode_chs(0),                         # Start CHS (LBA 0)
                    0x17,                                  # Hidden HPFS/NTFS (isohybrid standard)
                    encode_chs(total_sectors_512 - 1),     # End CHS
                    0,                                     # Start LBA = 0 (makes partition 1 mountable as ISO-9660)
                    total_sectors_512,                     # Sector count
                )
                assert mbr_boot[510:512] == b'\x55\xaa'
                f.seek(0)
                f.write(mbr_boot)
                f.flush()
                os.fsync(f.fileno())

            # 5) Independent post-write verification of final ISO image.
            verify_final_iso(
                tmp_iso,
                expected_kernel_lba=kernel_lba,
                expected_kernel_len=len(kernel_data),
                expected_kernel_crc32=kernel_crc32,
                expected_boot_lba=iso_boot_lba,
            )

            tmp_iso.replace(output_iso)
        finally:
            tmp_iso.unlink(missing_ok=True)

    final_size = output_iso.stat().st_size
    print(f'{output_iso}: {final_size:,} bytes ({final_size / (1024 * 1024):.2f} MiB)')
    print(f'  Kernel       : {len(kernel_data):,} bytes @ ISO LBA {kernel_lba} (512B LBA {kernel_lba * 4}), CRC-32 0x{kernel_crc32:08X}')
    print(f'  El Torito    : BOOT/ISO_BOOT.BIN @ ISO LBA {iso_boot_lba}, catalog @ ISO LBA {boot_cat_lba} (verified)')
    print(f'  Hybrid MBR   : 0x55AA active partition 1 (type 0x17, {final_size // SECTOR_512:,} sectors, verified)')
    if image_path is not None:
        print(f'  Disk Payload : VIBEOS/VIBEOS.IMG ({img_size:,} bytes) @ ISO LBA {img_lba}')
    print(f'  USB flash    : sudo dd if={output_iso} of=/dev/sdX bs=4M status=progress oflag=sync')
    print(f'  QEMU CD-ROM  : qemu-system-x86_64 -m 512 -cdrom {output_iso} -serial stdio')
    print(f'  QEMU USB/HDD : qemu-system-x86_64 -m 512 -drive file={output_iso},format=raw,if=ide -serial stdio')


def verify_final_iso(
    iso_path: Path,
    expected_kernel_lba: int,
    expected_kernel_len: int,
    expected_kernel_crc32: int,
    expected_boot_lba: int,
) -> None:
    with iso_path.open('rb') as f:
        # Check Hybrid MBR at offset 0.
        mbr = f.read(ISO_BOOT_BYTES)
        if mbr[510:512] != b'\x55\xaa':
            raise RuntimeError('Verification failed: Hybrid MBR missing 0x55AA signature')
        if struct.unpack_from('<I', mbr, 8)[0] != 0:
            raise RuntimeError('Verification failed: Hybrid MBR bi_pvd must be 0')
        part_status, _, part_type, _, part_lba, part_cnt = MBR_PART_ENTRY.unpack_from(mbr, 446)
        if part_status != 0x80 or part_type != 0x17 or part_lba != 0 or part_cnt == 0:
            raise RuntimeError('Verification failed: Hybrid MBR partition entry 1 invalid')
        if mbr[VIBEISO_HDR_OFFSET:VIBEISO_HDR_OFFSET + 8] != b'VIBEISO1' or mbr[-4:] != b'VST1':
            raise RuntimeError('Verification failed: Hybrid MBR VIBEISO1/VST1 markers invalid')

        # Check El Torito Boot Catalog & CD boot image.
        verify_eltorito_catalog(f, expected_boot_lba)
        f.seek(expected_boot_lba * ISO_BLOCK)
        cd_boot = f.read(ISO_BOOT_BYTES)
        bi_pvd, bi_file, bi_length, bi_csum = BOOT_INFO_TABLE.unpack_from(cd_boot, 8)
        if bi_pvd != 16 or bi_file != expected_boot_lba or bi_length != ISO_BOOT_BYTES:
            raise RuntimeError('Verification failed: El Torito Boot Info Table corrupted')
        if bi_csum != compute_boot_info_csum(cd_boot):
            raise RuntimeError('Verification failed: El Torito Boot Info Table checksum invalid')

        hdr = VIBEISO_HDR.unpack_from(cd_boot, VIBEISO_HDR_OFFSET)
        if hdr[0] != b'VIBEISO1' or hdr[1] != expected_kernel_lba or hdr[2] != expected_kernel_len or hdr[3] != expected_kernel_crc32:
            raise RuntimeError('Verification failed: VIBEISO1 header mismatch in CD boot image')

        # Check actual kernel payload CRC-32 directly inside the final ISO.
        f.seek(expected_kernel_lba * ISO_BLOCK)
        iso_kernel = f.read(expected_kernel_len)
        actual_crc = zlib.crc32(iso_kernel) & 0xFFFFFFFF
        if actual_crc != expected_kernel_crc32:
            raise RuntimeError(
                f'Verification failed: ISO kernel CRC-32 0x{actual_crc:08X} != 0x{expected_kernel_crc32:08X}'
            )


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description='Build VibeOS hybrid bootable El Torito CD/DVD + USB MBR installer ISO.'
    )
    parser.add_argument('output', type=Path, help='Output ISO path (e.g. build/vibeos-installer.iso)')
    parser.add_argument('--build', type=Path, default=Path('build'), help='Build directory containing kernel.bin, boot.bin, stage2.bin')
    parser.add_argument('--image', type=Path, default=None, help='Optional vibeos.img disk image to embed under VIBEOS/VIBEOS.IMG')
    parser.add_argument('--boot-asm', type=Path, default=repo_root / 'boot' / 'iso_boot.asm', help='Path to boot/iso_boot.asm')
    parser.add_argument('--iso-boot', type=Path, default=None, help='Optional prebuilt 4096-byte iso_boot.bin')
    parser.add_argument('--video-width', type=int, default=None, help='Preferred VBE width (default: from video.cfg or 1280)')
    parser.add_argument('--video-height', type=int, default=None, help='Preferred VBE height (default: from video.cfg or 800)')
    parser.add_argument('--timeout', type=int, default=3, help='Boot menu auto-boot timeout in seconds (0..99, default: 3)')
    parser.add_argument('--volume-id', default='VIBEOS_INSTALL', help='ISO-9660 volume label (max 32 chars)')
    args = parser.parse_args()

    if not (0 <= args.timeout <= 99):
        parser.error('--timeout must be between 0 and 99')
    vol_id = ''.join(ch if ch.isalnum() or ch == '_' else '_' for ch in args.volume_id.upper())[:32] or 'VIBEOS_INSTALL'

    cfg_w, cfg_h = read_video_cfg(args.build)
    video_w = args.video_width if args.video_width is not None else cfg_w
    video_h = args.video_height if args.video_height is not None else cfg_h
    if not (320 <= video_w <= 1920 and 200 <= video_h <= 1080):
        parser.error('Video dimensions must be between 320x200 and 1920x1080')

    try:
        build_hybrid_iso(
            output_iso=args.output,
            build_dir=args.build,
            boot_asm=args.boot_asm,
            iso_boot_override=args.iso_boot,
            image_path=args.image,
            video_w=video_w,
            video_h=video_h,
            timeout_sec=args.timeout,
            volume_id=vol_id,
        )
    except Exception as exc:
        print(f'build-iso: error: {exc}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
