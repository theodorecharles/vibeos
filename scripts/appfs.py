#!/usr/bin/env python3
"""Append a read-only VibeOS application volume to a NEW copy of a raw disk.

    python3 scripts/appfs.py build/vibeos.img build/apps.img --appdir build/appdir

The 128 MiB base is byte-for-byte preserved. LBA 262144 contains one header
sector, followed by a sorted table (two 256-byte records per sector) and the
files, each padded to the next sector. Paths are absolute and case sensitive.
All CRCs use IEEE CRC-32 for accidental corruption detection, not authentication.
"""
import argparse
import contextlib
import os
from pathlib import Path
import shutil
import stat
import struct
import tempfile
import zlib

from disk_access import offline_disk

SECTOR = 512
BASE_SIZE = 128 * 1024 * 1024
MAX_FILES = 65536
MAX_LBA = 1 << 28
PATH_SIZE = 240
MAGIC = b"VIBEAPP1"
HEADER = struct.Struct("<8sIII488xI")  # Magic, count, end LBA, directory CRC, header CRC
ENTRY = struct.Struct("<240sIIII")    # Path, byte count, start LBA, file CRC, record CRC
CHUNK = 1024 * 1024


def _sectors(size):
    return (size + SECTOR - 1) // SECTOR


def _check_path(name):
    if (not name.startswith(b"/") or len(name) >= PATH_SIZE or
            any(x < 32 or x > 126 or x == 92 for x in name) or
            any(component in (b"", b".", b"..") for component in name[1:].split(b"/"))):
        raise OSError(f"AppFS requires a canonical printable ASCII path under {PATH_SIZE} bytes: {name!r}")


def _checked(record):
    return record[:-4] + struct.pack("<I", zlib.crc32(record[:-4]))


def _stream(source, size, destination=None):
    crc = 0
    while size:
        chunk = source.read(min(size, CHUNK))
        if not chunk:
            raise OSError("Unexpected EOF reading AppFS data")
        if destination is not None:
            destination.write(chunk)
        crc = zlib.crc32(chunk, crc)
        size -= len(chunk)
    return crc


def validate(path):
    """Reject unknown or corrupt tails before replacing any existing app volume."""
    with Path(path).open("rb") as disk:
        size = os.fstat(disk.fileno()).st_size
        if size == BASE_SIZE:
            return
        if size < BASE_SIZE + 2 * SECTOR or size % SECTOR or size > MAX_LBA * SECTOR:
            raise OSError("Invalid AppFS disk size. Use a separate BUILD_DIR.")
        disk.seek(BASE_SIZE)
        header = disk.read(SECTOR)
        if len(header) != SECTOR:
            raise OSError("Truncated AppFS header")
        magic, count, end, directory_crc, _ = HEADER.unpack(header)
        if (magic != MAGIC or count < 1 or count > MAX_FILES or end != size // SECTOR or
                header != _checked(HEADER.pack(MAGIC, count, end, directory_crc, 0))):
            raise OSError("Unrecognized or damaged AppFS header. Use a separate BUILD_DIR.")
        index_size = _sectors(count * ENTRY.size) * SECTOR
        directory = disk.read(index_size)
        if (len(directory) != index_size or zlib.crc32(directory) != directory_crc or
                any(directory[count * ENTRY.size:])):
            raise OSError("Invalid AppFS index")
        previous = b""
        for i in range(count):
            record = directory[i * ENTRY.size:(i + 1) * ENTRY.size]
            field, length, lba, crc, _ = ENTRY.unpack(record)
            name = field.rstrip(b"\0")
            _check_path(name)
            if (name <= previous or _checked(record) != record or
                    lba * SECTOR != disk.tell() or lba + _sectors(length) > end):
                raise OSError(f"Invalid AppFS record {i}")
            previous = name
            if _stream(disk, length) != crc or disk.read(-length % SECTOR) != bytes(-length % SECTOR):
                raise OSError(f"Corrupt AppFS data in {name!r}")
        if disk.tell() != size:
            raise OSError("Unaccounted data after AppFS")


def _collect(root, image):
    if root.is_symlink() or not root.is_dir():
        raise OSError("AppFS source must be a directory, not a symlink")
    if image.resolve().is_relative_to(root.resolve()):
        raise OSError("AppFS disk must reside outside the application directory")
    files = []

    def visit(folder):
        for child in folder.iterdir():
            name = b"/" + os.fsencode(child.relative_to(root))
            _check_path(name)
            info = child.lstat()
            if stat.S_ISDIR(info.st_mode):
                visit(child)
            elif not stat.S_ISREG(info.st_mode):
                raise OSError(f"Refusing AppFS symlink or special file {child}")
            elif info.st_size >= 1 << 32 or len(files) == MAX_FILES:
                raise OSError(f"AppFS limit exceeded at {child}")
            elif image.samefile(child):
                raise OSError(f"Refusing to pack disk image {child} into itself")
            else:
                files.append((name, child, info))

    visit(root)
    if not files:
        raise OSError("AppFS source directory is empty")
    return sorted(files)


def pack(target, appdir):
    """Install onto a temporary disk only. Caller owns atomic publication."""
    target = Path(target)
    validate(target)
    files = _collect(Path(appdir), target)
    directory = bytearray(_sectors(len(files) * ENTRY.size) * SECTOR)
    first = BASE_SIZE // SECTOR + 1 + len(directory) // SECTOR
    end = first + sum(_sectors(info.st_size) for _, _, info in files)
    if end > MAX_LBA:
        raise OSError("AppFS exceeds the ATA LBA28 disk limit")

    def open_source(path, flags):
        return os.open(path, flags | os.O_NOFOLLOW | os.O_NONBLOCK)

    with target.open("r+b") as disk:
        disk.seek(first * SECTOR)
        for i, (name, path, info) in enumerate(files):
            lba = disk.tell() // SECTOR
            with open(path, "rb", opener=open_source) as source:
                if not os.path.samestat(info, os.fstat(source.fileno())):
                    raise OSError(f"AppFS source changed while packing {path}")
                crc = _stream(source, info.st_size, disk)
                if source.read(1) or os.fstat(source.fileno()).st_mtime_ns != info.st_mtime_ns:
                    raise OSError(f"AppFS source changed while packing {path}")
            disk.write(bytes(-info.st_size % SECTOR))
            record = ENTRY.pack(name, info.st_size, lba, crc, 0)
            directory[i * ENTRY.size:(i + 1) * ENTRY.size] = _checked(record)
        disk.truncate()
        disk.seek(BASE_SIZE)
        disk.write(_checked(HEADER.pack(MAGIC, len(files), end, zlib.crc32(directory), 0)))
        disk.write(directory)
        disk.flush()
        os.fsync(disk.fileno())
    return len(files)


def _copy(base, output, appdir):
    if output.exists() or output.is_symlink():
        raise OSError("Output exists. Choose a new path.")
    if base.with_suffix(".build.lock").resolve() == output.with_suffix(".build.lock").resolve():
        raise OSError("Choose a distinct output name for the disk lock")
    if any(p.resolve().is_relative_to(appdir.resolve()) for p in (base, output)):
        raise OSError("Keep the application directory separate from both disks")
    with contextlib.ExitStack() as locks:
        for path in sorted((base, output), key=lambda p: p.with_suffix(".build.lock").resolve()):
            locks.enter_context(offline_disk(path))
        with tempfile.NamedTemporaryFile(dir=output.parent, prefix=output.name + ".", delete=False) as tmp:
            target = Path(tmp.name)
        try:
            shutil.copyfile(base, target)
            count = pack(target, appdir)
            # Atomic publication without replacing an existing file, even on a race.
            os.link(target, output)
            return count
        finally:
            target.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--appdir", type=Path, required=True)
    args = parser.parse_args()
    try:
        count = _copy(args.base, args.output, args.appdir)
    except OSError as error:
        parser.exit(1, f"appfs: {error}\n")
    print(f"{args.output}: {count} application files, {args.output.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
