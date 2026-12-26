#!/usr/bin/env python3
"""Verify disk preservation. Add --boot to test both kernel extents under QEMU."""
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
HEAD = 2048 - 16
TAIL = 4096 * SECTOR
CAPACITY = HEAD + 8191 - 4096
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


def loader(build, sectors, success=True):
    result = subprocess.run(["nasm", "-f", "bin", f"-DKERNEL_SECTORS={sectors}",
                             ROOT / "boot/stage2.asm", "-o", build / "stage2.bin"],
                            capture_output=True, text=True)
    check((result.returncode == 0) == success, f"loader size {sectors}: {result.stderr}")


def boot_extents(build, disk):
    """Check every payload word against its physical address, including the final sector."""
    subprocess.run(["nasm", "-f", "bin", ROOT / "boot/boot.asm", "-o", build / "boot.bin"], check=True)
    probe = build / "probe.asm"
    probe.write_text("""
        [bits 32]
        [org 0x100000]
        mov esi, 0x100000 + 512
    verify:
        cmp [esi], esi
        jne bad
        add esi, 4
        cmp esi, 0x100000 + KERNEL_SECTORS * 512
        jb verify
        mov eax, 16
        jmp report
    bad:
        mov eax, 17
    report:
        out 0xf4, eax
        hlt
        times 512-($-$$) db 0
    """)
    # Ensure a naive contiguous read would fail across the VibeFS boundary.
    put(disk, 2048 * SECTOR, b"VIBEFS2" + bytes(505))
    for sectors in (HEAD, HEAD + 1, 4096, CAPACITY):
        loader(build, sectors)
        subprocess.run(["nasm", "-f", "bin", f"-DKERNEL_SECTORS={sectors}",
                        probe, "-o", build / "kernel.bin"], check=True)
        payload = bytearray((sectors - 1) * SECTOR)
        for i in range(0, len(payload), 4):
            struct.pack_into("<I", payload, i, 0x100000 + SECTOR + i)
        with (build / "kernel.bin").open("ab") as f:
            f.write(payload)
        command("build-image.py", disk, "--build", build)
        result = subprocess.run(["qemu-system-i386", "-machine", "pc", "-m", "128",
                                 "-drive", f"file={disk},format=raw,if=ide", "-snapshot",
                                 "-nic", "none", "-display", "none", "-no-reboot",
                                 "-device", "isa-debug-exit,iobase=0xf4,iosize=4"], timeout=15)
        check(result.returncode == 33, f"QEMU boot extent mismatch at {sectors} sectors")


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
        2600 * SECTOR: b"SECOND-USER-DIRECTORY",
        2609 * SECTOR: b"THIRD-USER-DIRECTORY",
        3584 * SECTOR: b"VIBEACC\1" + b"account journal",
        3711 * SECTOR: b"VIBECMT\1" + b"commit marker",
        HEADER: b"OLD-WAD-HEADER" * 20,
        DATA: b"ORIGINAL-WAD-DATA" * 50,
        SAVES: b"DOOM-SAVEGAME" * 300,
        229376 * SECTOR: b"SECOND-USER-DATA",
        245760 * SECTOR: b"THIRD-USER-DATA",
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
    check(digest(disk) == original_hash, "legacy loader cannot install a split kernel")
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

    # AppFS extends a disk without moving any existing guest sectors. Rebuilds
    # with no --appdir preserve it, and replacing the app tree keeps user data.
    apps = directory / "appdir"
    (apps / "bin").mkdir(parents=True)
    elf = apps / "bin" / "sample"
    first = b"\x7fELF" + b"test-program" * 10000
    elf.write_bytes(first)
    command("build-image.py", disk, "--build", build, "--appdir", apps)
    check(read(disk, SIZE, 8) == b"VIBEAPP1", "AppFS metadata appended")
    check(read(disk, SIZE + 2 * SECTOR, len(first)) == first, "application larger than 64 KiB")
    tail = read(disk, SIZE, disk.stat().st_size - SIZE)
    (build / "kernel.bin").write_bytes(b"UPDATED-KERNEL")
    command("build-image.py", disk, "--build", build)
    check(read(disk, 16 * SECTOR, 14) == b"UPDATED-KERNEL", "rebuild updates kernel on extended disk")
    check(read(disk, SIZE, len(tail)) == tail, "kernel-only rebuild preserves AppFS")
    elf.write_bytes(b"\x7fELFnew")
    command("build-image.py", disk, "--build", build, "--appdir", apps)
    check(disk.stat().st_size == SIZE + 3 * SECTOR, "replacement trims old program sectors")
    check(read(disk, SIZE + 2 * SECTOR, 7) == elf.read_bytes(), "replacement installs new program")
    for offset, data in markers.items():
        if offset not in (HEADER, DATA):
            check(read(disk, offset, len(data)) == data, f"AppFS rebuild retains user data at {offset}")
    check(read(disk, DATA, len(wad_bytes)) == wad_bytes, "AppFS rebuild retains installed WAD")
    saved = digest(disk)
    command("build-image.py", disk, "--build", build, "--appdir", directory / "missing", success=False)
    check(digest(disk) == saved, "app packing failure is atomic")

    # Grow an old image past the superblock without changing a byte of
    # its account journal, home volumes, legacy slots, IWAD, saves or AppFS.
    put(disk, 2569 * SECTOR - 128, b"LEGACY" * 20)
    put(disk, TAIL - 8, b"RESERVED")
    untouched = [(2048 * SECTOR, read(disk, 2048 * SECTOR, TAIL - 2048 * SECTOR)),
                 (HEADER, read(disk, HEADER, 2 * SECTOR)),
                 (SAVES, read(disk, SAVES, 4096)),
                 (229376 * SECTOR, markers[229376 * SECTOR]),
                 (245760 * SECTOR, markers[245760 * SECTOR]),
                 (SIZE, read(disk, SIZE, 3 * SECTOR))]
    prefix = bytes(range(256)) * (HEAD * 2)
    loader(build, HEAD + 1)
    (build / "kernel.bin").write_bytes(prefix + b"X")
    matching_stage = (build / "stage2.bin").read_bytes()
    (build / "stage2.bin").write_bytes(matching_stage[:-4] + struct.pack('<I', 8192))
    before = digest(disk)
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == before, "mismatched loader extent boundaries rejected atomically")
    (build / "stage2.bin").write_bytes(matching_stage)
    command("build-image.py", disk, "--build", build)
    check(read(disk, 16 * SECTOR, len(prefix)) == prefix, "first kernel extent")
    check(read(disk, TAIL, SECTOR) == b"X" + bytes(SECTOR - 1), "split at one byte and sector padding")
    (build / "kernel.bin").write_bytes(prefix + bytes(513))
    before = digest(disk)
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == before, "mismatched loader length is rejected atomically")
    loader(build, CAPACITY)
    payload = b"EXTENDED" * ((HEADER - TAIL) // 8)
    (build / "kernel.bin").write_bytes(prefix + payload)
    put(disk, HEADER - 1, b"?")
    before = digest(disk)
    command("build-image.py", disk, "--build", build, success=False)
    check(digest(disk) == before, "unknown contents in the extension are preserved")
    put(disk, HEADER - 1, b"\0")
    command("build-image.py", disk, "--build", build)
    check(read(disk, TAIL, len(payload)) == payload, "maximum second extent")
    for offset, data in untouched:
        check(read(disk, offset, len(data)) == data, f"extent preserves LBA {offset // SECTOR}")
    before = digest(disk)
    (build / "kernel.bin").write_bytes(prefix + payload + b"!")
    command("build-image.py", disk, "--build", build, success=False, optimize=True)
    check(digest(disk) == before, "overflow past the second extent rejected atomically")
    loader(build, CAPACITY + 1, success=False)
    loader(build, HEAD)
    (build / "kernel.bin").write_bytes(prefix)
    command("build-image.py", disk, "--build", build)
    check(read(disk, TAIL, len(payload)) == bytes(len(payload)), "released kernel sectors cleared")
    if "--boot" in sys.argv:
        boot_extents(build, disk)

    put(disk, SIZE, b"FOREIGN!")
    foreign = digest(disk)
    command("build-image.py", disk, "--build", build, success=False)
    command("build-image.py", disk, "--build", build, "--appdir", apps, success=False, optimize=True)
    check(digest(disk) == foreign, "unknown disk tail is never truncated or replaced")

print(f"PASS: {checks} disk build, preservation, IWAD installation and rejection checks")
