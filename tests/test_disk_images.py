#!/usr/bin/env python3
"""Build/install against temporary disks; verify desktop data and saves survive."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SECTOR = 512
SIZE = 128 * 1024 * 1024
HEADER = 8191 * SECTOR
DATA = 8192 * SECTOR
SAVES = 196608 * SECTOR
checks = 0


def check(condition, message):
    global checks
    checks += 1
    if not condition:
        raise AssertionError(message)


def command(script, *args, success=True, optimize=False):
    result = subprocess.run([sys.executable, *(["-O"] if optimize else []), str(ROOT / "scripts" / script), *map(str, args)],
                            text=True, capture_output=True)
    check((result.returncode == 0) == success, f"{script}: {result.stdout}{result.stderr}")


def read(path, offset, count):
    with path.open("rb") as f:
        f.seek(offset)
        return f.read(count)


def put(path, offset, contents):
    with path.open("r+b") as f:
        f.seek(offset)
        f.write(contents)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").digest()


with tempfile.TemporaryDirectory(prefix="vibeos-disk-test-") as temporary:
    directory = Path(temporary)
    build = directory / "build"
    build.mkdir()
    boot = bytes(510) + b"\x55\xaa"
    stage = b"SECOND-STAGE" * 200
    kernel = b"KERNEL-CONTENTS" * 170
    (build / "boot.bin").write_bytes(boot)
    (build / "stage2.bin").write_bytes(stage)
    (build / "kernel.bin").write_bytes(kernel)
    disk = directory / "test.img"
    command("build-image.py", disk, "--build", build)
    check(disk.stat().st_size == SIZE, "disk must be 128 MiB")
    check(read(disk, 0, 512) == boot, "boot sector placement")
    check(read(disk, 512, 15 * 512) == stage.ljust(15 * 512, b"\0"), "stage/padding placement")
    check(read(disk, 16 * 512, len(kernel)) == kernel, "kernel placement")
    markers = {
        2048 * 512: b"VIBEFS2\0desktop directory and file data" * 100,
        HEADER: b"OLD-WAD-HEADER" * 20,
        DATA: b"ORIGINAL-WAD-DATA" * 50,
        SAVES: b"DOOM-SAVEGAME" * 300,
        SIZE - 4096: b"LAST-DISK-SECTOR" * 20,
    }
    for offset, data in markers.items():
        put(disk, offset, data)
    new_kernel = b"NEW" * 100
    (build / "kernel.bin").write_bytes(new_kernel)
    command("build-image.py", disk, "--build", build)
    check(read(disk, 16 * 512, len(new_kernel)) == new_kernel, "kernel actually updates")
    for offset, data in markers.items():
        check(read(disk, offset, len(data)) == data, f"rebuild preserves data at {offset}")
    original_hash = digest(disk)
    (build / "kernel.bin").write_bytes(bytes((2048 - 16) * 512 + 1))
    command("build-image.py", disk, "--build", build, success=False)
    command("build-image.py", disk, "--build", build, success=False, optimize=True)
    check(digest(disk) == original_hash, "oversized kernel rejection preserves original disk")
    (build / "kernel.bin").write_bytes(b"")
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == original_hash, "empty kernel rejection preserves original disk")
    (build / "kernel.bin").write_bytes(new_kernel)
    (build / "stage2.bin").write_bytes(bytes(4097))
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == original_hash, "oversized stage rejection preserves original disk")
    (build / "stage2.bin").write_bytes(stage)
    (build / "boot.bin").write_bytes(bytes(512))
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == original_hash, "bad boot signature rejection preserves original disk")
    # Minimal structurally valid IWAD with one named lump and a directory.
    wad = directory / "fixture.wad"
    payload = b"WAD PAYLOAD TEST\0"
    wad_bytes = struct.pack("<4sII", b"IWAD", 1, 12 + len(payload)) + payload
    wad_bytes += struct.pack("<II8s", 12, len(payload), b"TESTLUMP")
    wad.write_bytes(wad_bytes)
    command("doom-assets.py", "install", disk, wad)
    magic, length, lba, name = struct.unpack("<8sII32s", read(disk, HEADER, 48))
    check((magic, length, lba, name.rstrip(b"\0")) == (b"VIBEWAD1", len(wad_bytes), 8192, b"fixture.wad"),
          "installed header layout")
    check(read(disk, DATA, len(wad_bytes)) == wad_bytes, "installed WAD bytes")
    check(read(disk, DATA + len(wad_bytes), 512 - len(wad_bytes)) == bytes(512 - len(wad_bytes)), "WAD padding")
    for offset in (2048 * 512, SAVES, SIZE - 4096):
        check(read(disk, offset, len(markers[offset])) == markers[offset], "WAD install preserves filesystem/saves")
    installed_hash = digest(disk)
    for bad in (
        b"bad",
        struct.pack("<4sII", b"PWAD", 1, 12) + bytes(16),
        struct.pack("<4sII", b"IWAD", 0, 12),
        struct.pack("<4sII", b"IWAD", 1, 500),
        struct.pack("<4sII", b"IWAD", 1, 12) + struct.pack("<II8s", 1000, 1, b"INVALID"),
        struct.pack("<4sII", b"IWAD", 1, 12) + struct.pack("<II8s", 12, 0xffffffff, b"OVERFLOW"),
    ):
        wad.write_bytes(bad)
        command("doom-assets.py", "install", disk, wad, success=False)
        check(digest(disk) == installed_hash, "malformed IWAD leaves disk untouched")
    with wad.open("wb") as f:
        f.truncate(SAVES - DATA + 1)
    command("doom-assets.py", "install", disk, wad, success=False)
    check(digest(disk) == installed_hash, "oversized IWAD leaves disk untouched")
    wad.write_bytes(wad_bytes)
    with wad.open("r+b") as f:
        f.truncate(64 * 1024 * 1024 + 1)
    command("doom-assets.py", "install", disk, wad, success=False)
    check(digest(disk) == installed_hash, "IWAD above runtime64MiB limit leaves disk untouched")
    wad.write_bytes(wad_bytes)
    too_small = directory / "small.img"
    too_small.write_bytes(b"old disk")
    command("doom-assets.py", "install", too_small, wad, success=False)
    check(too_small.read_bytes() == b"old disk", "small disk rejection preserves data")
    # A subsequent kernel rebuild retains the newly installed header and WAD too.
    (build / "boot.bin").write_bytes(boot)
    command("build-image.py", disk, "--build", build)
    check(read(disk, HEADER, 8) == b"VIBEWAD1", "rebuild retains installed WAD header")
    check(read(disk, DATA, len(wad_bytes)) == wad_bytes, "rebuild retains installed WAD")
    check(read(disk, SAVES, len(markers[SAVES])) == markers[SAVES], "rebuild retains savegames")

print(f"PASS: {checks} disk build, preservation, IWAD installation and rejection checks")
