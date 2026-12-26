#!/usr/bin/env python3
"""Fetch licensed Freedoom data and install an IWAD into VibeOS's asset region."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import tempfile
import urllib.request
import zipfile
from disk_access import offline_disk

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.13.0"
URL = f"https://github.com/freedoom/freedoom/releases/download/v{VERSION}/freedoom-{VERSION}.zip"
SHA256 = "3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59"
HEADER_LBA = 8191
DATA_LBA = 8192
SAVE_LBA = 196608
SECTOR = 512
MAX_WAD_SIZE = min(64 * 1024 * 1024, (SAVE_LBA - DATA_LBA) * SECTOR)
DEFAULT_WAD = ROOT / "assets" / "freedoom2.wad"


def validate_wad(path):
    size = path.stat().st_size
    if size < 12 or size > MAX_WAD_SIZE:
        raise ValueError("IWAD must be between 12 bytes and the runtime limit of 64 MiB")
    with path.open("rb") as wad:
        magic, count, offset = struct.unpack("<4sII", wad.read(12))
        if magic != b"IWAD" or not count or count > 100000:
            raise ValueError("Expected an original DOOM/DOOM II/Freedoom IWAD")
        if offset > size or count * 16 > size - offset:
            raise ValueError("IWAD lump directory extends beyond the file")
        wad.seek(offset)
        for _ in range(count):
            position, length, _name = struct.unpack("<II8s", wad.read(16))
            if position > size or length > size - position:
                raise ValueError("IWAD contains an out-of-bounds lump")
    return size


def fetch():
    DEFAULT_WAD.parent.mkdir(parents=True, exist_ok=True)
    archive = DEFAULT_WAD.parent / f"freedoom-{VERSION}.zip"
    if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        print(f"Downloading Freedoom {VERSION} from its official release...", flush=True)
        with tempfile.NamedTemporaryFile(dir=archive.parent, delete=False) as temporary:
            temp_path = Path(temporary.name)
            try:
                with urllib.request.urlopen(URL, timeout=60) as response:
                    while chunk := response.read(1024 * 1024):
                        temporary.write(chunk)
                temporary.close()
                if hashlib.sha256(temp_path.read_bytes()).hexdigest() != SHA256:
                    raise ValueError("Freedoom archive checksum mismatch")
                os.replace(temp_path, archive)
            finally:
                temp_path.unlink(missing_ok=True)
    with zipfile.ZipFile(archive) as bundle:
        for name in ("freedoom2.wad", "COPYING.txt", "CREDITS.txt", "CREDITS-MUSIC.txt"):
            destination = DEFAULT_WAD.parent / (name if name.endswith(".wad") else "FREEDOOM-" + name)
            data = bundle.read(f"freedoom-{VERSION}/{name}")
            if not destination.exists() or destination.read_bytes() != data:
                destination.write_bytes(data)
    validate_wad(DEFAULT_WAD)
    print(f"Verified {DEFAULT_WAD.relative_to(ROOT)} ({DEFAULT_WAD.stat().st_size:,} bytes)")


def install(image, wad):
    size = validate_wad(wad)
    name = wad.name.lower().encode("ascii")
    if len(name) > 31 or not name.endswith(b".wad"):
        raise ValueError("IWAD basename must be ASCII and at most 31 bytes, ending .wad")
    if image.stat().st_size < SAVE_LBA * SECTOR:
        raise ValueError("Disk image is too small; build the current 128 MiB image first")
    header = bytearray(SECTOR)
    struct.pack_into("<8sII32s", header, 0, b"VIBEWAD1", size, DATA_LBA, name)
    with image.open("r+b") as disk, wad.open("rb") as data:
        # Make an interrupted install appear absent, never partially valid.
        disk.seek(HEADER_LBA * SECTOR)
        disk.write(bytes(SECTOR))
        disk.flush()
        os.fsync(disk.fileno())
        disk.seek(DATA_LBA * SECTOR)
        while chunk := data.read(1024 * 1024):
            disk.write(chunk)
        if size % SECTOR:
            disk.write(bytes(SECTOR - size % SECTOR))
        disk.flush()
        os.fsync(disk.fileno())
        disk.seek(HEADER_LBA * SECTOR)
        disk.write(header)
        disk.flush()
        os.fsync(disk.fileno())
    print(f"Installed {wad.name} into {image}; desktop files and DOOM saves retained")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    subparsers.add_parser("fetch")
    command = subparsers.add_parser("install")
    command.add_argument("image", type=Path)
    command.add_argument("wad", type=Path, nargs="?", default=DEFAULT_WAD)
    args = parser.parse_args()
    try:
        if args.command == "fetch":
            fetch()
        else:
            with offline_disk(args.image):
                install(args.image, args.wad)
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        parser.exit(1, f"doom-assets: {error}\n")


if __name__ == "__main__":
    main()
