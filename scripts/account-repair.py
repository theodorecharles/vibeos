#!/usr/bin/env python3
"""Finish one interrupted VibeOS account commit on a new, offline image.

Only use this on a private copy after a power loss during account creation.
It preserves the original password verifier and requires that password at login.
"""
import argparse
import contextlib
import fcntl
import hashlib
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import tempfile

from appfs import BASE_SIZE, SECTOR, validate
from disk_access import offline_disk

FIRST, COUNT, LIMIT = 3584, 128, 3
ZERO = bytes(SECTOR)
RECORD = struct.Struct("<8sII32s24s32s32s344s32s")
MARKER = struct.Struct("<8sI468x32s")
LOADER = struct.Struct("<8sIIII")


def missing_marker(extent):
    """Match kernel/accounts.inc and accept only an incomplete final marker."""
    if len(extent) != COUNT * SECTOR:
        raise OSError("Truncated account storage")
    sectors = [extent[i:i + SECTOR] for i in range(0, len(extent), SECTOR)]
    names, salts, markers = set(), set(), []
    previous = bytes(32)
    for index, data in enumerate(sectors[:LIMIT]):
        if data == ZERO:
            break
        magic, seq, rounds, parent, field, salt, verifier, padding, digest = RECORD.unpack(data)
        name = field.rstrip(b"\x00")
        if (magic != b"VIBEACC\x01" or seq != index + 1 or rounds != 600000 or
                parent != previous or any(padding) or not any(salt) or not any(verifier) or
                not re.fullmatch(rb"[A-Za-z0-9][A-Za-z0-9_.-]{0,19}", name) or
                name.lower() in names or salt in salts or
                hashlib.sha256(data[:-32]).digest() != digest):
            raise OSError(f"Invalid account record at sector {FIRST + index}")
        names.add(name.lower())
        salts.add(salt)
        markers.append(MARKER.pack(b"VIBECMT\x01", seq, digest))
        previous = digest

    n = len(markers)
    if not n or any(data != ZERO for data in sectors[n:COUNT - n]):
        raise OSError("Missing records or unexpected data in the reserved account area")
    for index, expected in enumerate(markers[:-1]):
        if sectors[COUNT - 1 - index] != expected:
            raise OSError("An earlier account marker is missing or damaged")
    actual, expected = sectors[COUNT - n], markers[-1]
    if actual == expected:
        raise OSError("All accounts are already committed")
    # Writes start in a blank sector. A torn write can leave a prefix of
    # the exact marker with only zeros after it. Never replace foreign bytes.
    if not expected.startswith(actual.rstrip(b"\x00")):
        raise OSError("The final marker contains unexpected data")
    return FIRST + COUNT - n, expected


def check_image(source):
    size = os.fstat(source.fileno()).st_size
    if size < BASE_SIZE or size % SECTOR:
        raise OSError("Expected a complete raw VibeOS image")
    header = source.read(9 * SECTOR)
    if len(header) != 9 * SECTOR or header[510:512] != b"\x55\xaa":
        raise OSError("Invalid boot sector")
    magic, count, head, tail, end = LOADER.unpack(header[-LOADER.size:])
    if (magic != b"VBKSPAN1" or (head, tail, end) != (2032, 4096, 8191)
            or not 1 <= count <= head + end - tail):
        raise OSError("Unrecognized VibeOS boot layout")
    source.seek(FIRST * SECTOR)
    return missing_marker(source.read(COUNT * SECTOR))


def repair(source_path, output):
    if output.exists() or output.is_symlink():
        raise OSError("Output already exists. Choose an unused name.")
    info = source_path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
        raise OSError("Use a private regular file copy with no links")
    locks = set()
    for path in (source_path, output):
        lock = path.with_suffix(".build.lock")
        if (path.suffix.lower() not in (".img", ".raw") or lock in locks or lock.is_symlink() or
                (lock.exists() and (not lock.is_file() or lock.stat().st_nlink != 1)) or
                any(path.with_suffix(ext).exists() for ext in (".vmx", ".vmdk", ".vmx.lck"))):
            raise OSError("Use separate raw .img or .raw names away from VM configuration files")
        locks.add(lock)

    with contextlib.ExitStack() as stack:
        for path in sorted((source_path, output), key=lambda p: p.with_suffix(".build.lock")):
            stack.enter_context(offline_disk(path))
        fd = os.open(source_path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        src = stack.enter_context(os.fdopen(fd, "rb"))
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        fcntl.lockf(fd, fcntl.LOCK_SH | fcntl.LOCK_NB)
        if not os.path.samestat(info, os.fstat(fd)):
            raise OSError("Input file changed before opening")
        lba, marker = check_image(src)
        src.seek(0)
        # A same-directory temporary file is private (0600). link() publishes
        # without replacement only after the entire new image has been checked.
        with tempfile.NamedTemporaryFile(dir=output.parent, prefix=".vibe-repair-") as new:
            shutil.copyfileobj(src, new, 1024 * 1024)
            after = os.fstat(fd)
            if (new.tell() != info.st_size or after.st_mtime_ns != info.st_mtime_ns or
                    after.st_ctime_ns != info.st_ctime_ns or not os.path.samestat(info, source_path.lstat())):
                raise OSError("Input file changed during copy")
            new.seek(lba * SECTOR)
            new.write(marker)
            new.flush()
            os.fsync(new.fileno())
            new.seek(lba * SECTOR)
            if new.read(SECTOR) != marker:
                raise OSError("Marker verification failed")
            validate(new.name)  # Preserve and validate any AppFS extension.
            os.link(new.name, output)
    return lba


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--offline-copy", type=Path, required=True, help="Private raw image copy of a powered-off VM")
    parser.add_argument("--output", type=Path, required=True, help="New image file, never overwritten")
    args = parser.parse_args()
    try:
        src, dst = (p.parent.resolve() / p.name for p in (args.offline_copy, args.output))
        lba = repair(src, dst)
    except OSError as error:
        parser.exit(1, f"Repair refused. {error}\n")
    print(f"Completed the marker at sector {lba} in {dst}. The original password is required.")


if __name__ == "__main__":
    main()
