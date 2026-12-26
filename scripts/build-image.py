#!/usr/bin/env python3
"""Assemble atomically; preserve existing filesystem, WAD, and DOOM saves."""
import argparse
import os
from pathlib import Path
import shutil
import struct
import tempfile
from appfs import BASE_SIZE, pack, validate
from disk_access import offline_disk

SECTOR = 512
STAGE_SIZE = 8 * SECTOR
KERNEL_LBA = 16
HEAD_SECTORS = 2048 - KERNEL_LBA
TAIL_LBA = 4096  # Beyond the VibeFS metadata and 64 legacy 4 KiB file slots.
TAIL_END = 8191  # Exclude IWAD metadata.
MAX_SECTORS = HEAD_SECTORS + TAIL_END - TAIL_LBA
STAGE_RECORD = struct.Struct('<8sIIII')


def stage_sectors(stage):
    """Identify the two-extent loader and check the NASM disk layout."""
    if len(stage) == STAGE_SIZE:
        magic, count, head, tail, end = STAGE_RECORD.unpack_from(stage, STAGE_SIZE - STAGE_RECORD.size)
        if magic == b'VBKSPAN1':
            if not 0 < count <= MAX_SECTORS or (head, tail, end) != (HEAD_SECTORS, TAIL_LBA, TAIL_END):
                raise OSError('Invalid kernel extent layout in stage two')
            return count
    return 0  # Older loaders can read only the first extent.


def install_kernel(disk, kernel, count):
    """Retain all legacy sectors. Never claim space containing unknown data."""
    disk.seek(SECTOR)
    previous = stage_sectors(disk.read(STAGE_SIZE))
    old_tail = max(0, previous - HEAD_SECTORS) * SECTOR
    new_tail = max(0, count - HEAD_SECTORS) * SECTOR
    if new_tail > old_tail:
        disk.seek(TAIL_LBA * SECTOR + old_tail)
        if any(disk.read(new_tail - old_tail)):
            raise OSError('Kernel extension would overwrite unrecognized disk data. Use a separate BUILD_DIR.')
    payload = kernel.ljust(count * SECTOR, b'\0')
    split = HEAD_SECTORS * SECTOR
    disk.seek(KERNEL_LBA * SECTOR)
    disk.write(payload[:split])
    if old_tail or new_tail:
        disk.seek(TAIL_LBA * SECTOR)
        # Clear any previously owned sectors released by a smaller kernel.
        disk.write(payload[split:].ljust(old_tail, b'\0'))


p = argparse.ArgumentParser()
p.add_argument('output', type=Path)
p.add_argument('--build', type=Path, default=Path('build'))
p.add_argument('--appdir', type=Path, help='Replace the read-only application volume from this tree')
a = p.parse_args()
boot = (a.build / 'boot.bin').read_bytes()
stage = (a.build / 'stage2.bin').read_bytes()
kernel = (a.build / 'kernel.bin').read_bytes()
if len(boot) != 512 or boot[510:] != b'\x55\xaa':
    p.error('boot.bin must be a 512-byte boot sector with the 55 AA signature')
if not 0 < len(stage) <= STAGE_SIZE:
    p.error('stage2.bin must contain between 1 and 4096 bytes')
count = (len(kernel) + SECTOR - 1) // SECTOR
if not 0 < count <= MAX_SECTORS:
    p.error(f'kernel.bin must contain between 1 and {MAX_SECTORS * SECTOR} bytes')
try:
    loader_count = stage_sectors(stage)
    if (loader_count and loader_count != count) or (not loader_count and count > HEAD_SECTORS):
        p.error('stage2.bin does not match kernel.bin. Rebuild the second-stage loader.')
    with offline_disk(a.output):
        with tempfile.NamedTemporaryFile(dir=a.output.parent, prefix=a.output.name + '.', delete=False) as tmp:
            target = Path(tmp.name)
        try:
            if a.output.exists():
                extended = a.output.stat().st_size > BASE_SIZE
                if extended:
                    validate(a.output)
                if extended and a.appdir:
                    # Regenerate only the validated AppFS tail. Keep all other
                    # sectors, including saves and the two VibeFS banks.
                    with a.output.open('rb') as old, target.open('wb') as new:
                        remaining = BASE_SIZE
                        while remaining:
                            chunk = old.read(min(1024 * 1024, remaining))
                            if not chunk:
                                raise OSError('Existing disk shrank during copy')
                            new.write(chunk)
                            remaining -= len(chunk)
                else:
                    shutil.copyfile(a.output, target)
            with target.open('r+b') as disk:
                if disk.seek(0, os.SEEK_END) < BASE_SIZE:
                    disk.truncate(BASE_SIZE)
                install_kernel(disk, kernel, count)
                disk.seek(0)
                disk.write(boot)
                disk.write(stage.ljust((KERNEL_LBA - 1) * SECTOR, b'\0'))
                disk.flush()
                os.fsync(disk.fileno())
            if a.appdir:
                pack(target, a.appdir)
            if a.output.exists(): target.chmod(a.output.stat().st_mode & 0o777)
            target.replace(a.output)
        finally:
            target.unlink(missing_ok=True)
except OSError as error:
    p.exit(1, f'image: {error}\n')
print(f'{a.output}: {a.output.stat().st_size:,} bytes, kernel {len(kernel):,} bytes; user data preserved')
