#!/usr/bin/env python3
"""Assemble atomically; preserve existing filesystem, WAD, and DOOM saves."""
import argparse
import os
from pathlib import Path
import shutil

p = argparse.ArgumentParser()
p.add_argument('output', type=Path)
p.add_argument('--build', type=Path, default=Path('build'))
a = p.parse_args()
boot = (a.build / 'boot.bin').read_bytes()
stage = (a.build / 'stage2.bin').read_bytes()
kernel = (a.build / 'kernel.bin').read_bytes()
if len(boot) != 512 or boot[510:] != b'\x55\xaa':
    p.error('boot.bin must be a 512-byte boot sector with the 55 AA signature')
if not 0 < len(stage) <= 4096:
    p.error('stage2.bin must contain between 1 and 4096 bytes')
if not 0 < len(kernel) <= (2048 - 16) * 512:
    p.error('kernel.bin is empty or would overwrite VibeFS')
target = a.output.with_suffix('.img.tmp')
try:
    if a.output.exists():
        shutil.copyfile(a.output, target)
    else:
        target.touch()
    with target.open('r+b') as disk:
        disk.truncate(128 * 1024 * 1024)
        disk.seek(0)
        disk.write(boot)
        disk.write(stage.ljust(15 * 512, b'\0'))
        disk.write(kernel)
        disk.write(b'\0' * ((512 - len(kernel) % 512) % 512))
        disk.flush()
        os.fsync(disk.fileno())
    target.replace(a.output)
finally:
    target.unlink(missing_ok=True)
print(f'{a.output}: 128 MiB, kernel {len(kernel):,} bytes; existing data preserved')
