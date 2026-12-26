#!/usr/bin/env python3
"""Test the C AppFS reader and packer. Add --guest BUILD_DIR for a QEMU boot."""
import argparse
import ctypes as c
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import appfs

SECTOR = 512
BASE = 128 * 1024 * 1024
checks = 0


def check(condition, message):
    global checks
    checks += 1
    if not condition:
        raise AssertionError(message)


def rejects(function, *args):
    try:
        function(*args)
    except OSError:
        check(True, "")
    else:
        raise AssertionError(f"{function.__name__} accepted {args!r}")


def digest(path, length):
    h = hashlib.sha256()
    with path.open("rb") as f:
        while length:
            block = f.read(min(length, 1024 * 1024))
            if not block:
                raise AssertionError("Truncated disk")
            h.update(block)
            length -= len(block)
    return h.digest()


def cli(base, image, root, success=True):
    p = subprocess.run([sys.executable, "-O", str(ROOT / "scripts/appfs.py"),
                        str(base), str(image), "--appdir", str(root)],
                       text=True, capture_output=True)
    check((p.returncode == 0) == success and "Traceback" not in p.stderr, p.stdout + p.stderr)


class File(c.Structure):
    _fields_ = [("path", c.c_char * 240), ("size", c.c_uint), ("lba", c.c_uint),
                ("crc", c.c_uint), ("record_crc", c.c_uint)]


Reader = c.CFUNCTYPE(c.c_int, c.c_uint, c.c_uint, c.c_void_p)


def library(tmp):
    so = tmp / "appfs.so"
    subprocess.run(["gcc", "-std=gnu99", "-fPIC", "-shared", "-O2", "-Wall", "-Wextra",
                    "-Werror", "-ffreestanding", "-fno-builtin", "-o", str(so),
                    str(ROOT / "kernel/appfs.c")], check=True)
    lib = c.CDLL(str(so))
    f = c.POINTER(File)
    lib.appfs_mount.argtypes = [Reader]
    lib.appfs_count.argtypes = []
    lib.appfs_entry.argtypes = [c.c_uint, f]
    lib.appfs_open.argtypes = [c.c_char_p, f]
    lib.appfs_read.argtypes = [f, c.c_uint, c.c_void_p, c.c_uint]
    lib.appfs_load.argtypes = [f, c.c_void_p, c.c_uint]
    return lib


def read_checks(lib, original, files):
    tail = bytearray(original)
    invalid = []
    calls = []
    fail_lba = None

    @Reader
    def ata(lba, n, out):
        start = lba * SECTOR - BASE
        end = start + n * SECTOR
        if n < 1 or n > 128 or start < 0 or lba + n > 1 << 28:
            invalid.append((lba, n))
            return 0
        calls.append((lba, n))
        if end > len(tail) or (fail_lba is not None and lba <= fail_lba < lba + n):
            return 0
        c.memmove(out, bytes(tail[start:end]), end - start)
        return 1

    check(lib.appfs_mount(ata) == 1 and lib.appfs_count() == len(files), "mount volume")
    f = File()
    for index, (path, contents) in enumerate(sorted(files.items())):
        encoded = path.encode("ascii")
        check(lib.appfs_entry(index, f) and f.path == encoded, f"indexed {path}")
        check(lib.appfs_open(encoded, f) and f.size == len(contents), f"opened {path}")
        destination = c.create_string_buffer(f.size + 2)
        destination[0] = destination[-1] = b"!"
        check(lib.appfs_load(f, c.byref(destination, 1), f.size), f"loaded {path}")
        check(destination.raw == b"!" + contents + b"!", f"exact bytes {path}")
    check(not lib.appfs_entry(len(files), f), "invalid index")
    check(not lib.appfs_entry(0xffffffff, f), "wrapped index")
    for path in (None, b"", b"/", b"bin/a", b"//bin/a", b"/bin/a/", b"/bin/../bin/a", b"/./a",
                 b"/bin/./a", b"/bin/.", b"/bin/..", b"/bin/a\\b", b"/bin/A", b"/missing",
                 b"/bin/", b"/" + b"x" * 239, b"/a\n", b"/\xff"):
        check(not lib.appfs_open(path, f), f"invalid/missing path {path!r}")
    check(lib.appfs_open(b"/empty", f) and lib.appfs_load(f, None, 0), "empty file")
    data = files["/bin/a"]
    check(lib.appfs_open(b"/bin/a", f), "large file")
    for start, length in ((0, 0), (f.size, 0), (0, 1), (3, 37), (511, 4), (512, 512),
                          (512, 6144), (1, 131073), (f.size - 4097, 4097)):
        destination = c.create_string_buffer(length + 2)
        destination[0] = destination[-1] = b"!"
        calls.clear()
        check(lib.appfs_read(f, start, c.byref(destination, 1), length), "range read")
        check(destination.raw == b"!" + data[start:start+length] + b"!", "slice guards")
        if length > 65536:
            check(any(n == 128 for _, n in calls), "ATA bulk transfers")
    destination = c.create_string_buffer(f.size)
    for start, length in ((f.size, 1), (f.size + 1, 0), (f.size - 1, 2), (0xffffffff, 2),
                          (2, 0xffffffff)):
        check(not lib.appfs_read(f, start, destination, length), "out-of-range read")
    check(not lib.appfs_read(f, 0, None, 1), "null output")
    check(not lib.appfs_load(f, destination, f.size - 1), "insufficient capacity")
    fail_lba = f.lba + 129
    check(not lib.appfs_load(f, destination, f.size), "disk failure propagates")
    fail_lba = None
    payload = f.lba * SECTOR - BASE
    tail[payload + 17] ^= 1
    check(not lib.appfs_load(f, destination, f.size), "payload CRC failure")
    tail[payload + 17] ^= 1
    f.lba = 1
    check(not lib.appfs_read(f, 0, destination, 1), "tampered file handle")
    tail[SECTOR] ^= 1
    check(not lib.appfs_entry(0, f), "index tampering after mount")

    def unmounts(bad):
        tail[:] = bad
        check(not lib.appfs_mount(ata), "invalid volume mounted")
        check(lib.appfs_count() == 0 and not lib.appfs_entry(0, f), "failed mount cleared state")

    unmounts(b"")
    unmounts(original[:-1])
    for offset in (0, 8, 16, 20, 508, SECTOR, SECTOR + 243, SECTOR + 252, SECTOR + 512):
        damaged = bytearray(original)
        damaged[offset] ^= 1
        unmounts(damaged)

    # Recalculate CRCs to exercise structural checks independently of checksums.
    table_end = SECTOR + ((len(files) + 1) // 2) * SECTOR
    for offset, value in (
        (8, struct.pack("<I", 0)), (8, struct.pack("<I", 65537)), (12, struct.pack("<I", 1 << 29)),
        (20, b"x"), (SECTOR, b"x"), (SECTOR, b"/../bad\0"), (SECTOR, b"/" + b"a" * 239),
        (SECTOR, b"/a\0hidden"), (SECTOR + 240, struct.pack("<I", 0xffffffff)),
        (SECTOR + 244, struct.pack("<I", 1)), (SECTOR + 244, struct.pack("<I", 0xffffffff)),
        (SECTOR + 256, original[SECTOR:SECTOR+240]), (table_end - 1, b"X")
    ):
        damaged = bytearray(original)
        damaged[offset:offset+len(value)] = value
        for record in (SECTOR, SECTOR + 256):
            struct.pack_into("<I", damaged, record + 252, zlib.crc32(damaged[record:record + 252]))
        struct.pack_into("<I", damaged, 16, zlib.crc32(damaged[SECTOR:table_end]))
        struct.pack_into("<I", damaged, 508, zlib.crc32(damaged[:508]))
        unmounts(damaged)
    check(not invalid, f"invalid ATA requests {invalid}")


def guest_checks(tmp, build):
    """Run real programs on a fresh disk. No user disk data enters the test."""
    vm_type = runpy.run_path(str(ROOT / "scripts/test-os.py"))["VM"]
    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    apps = tmp / "programs"
    (apps / "bin").mkdir(parents=True)
    (apps / "share").mkdir()
    programs = build / "appdir/bin"
    shutil.copyfile(programs / "wc", apps / "bin/wc")
    lines = 131073
    data = b"VibeOS native volume\n" * lines
    (apps / "share/data.txt").write_bytes(data)
    lady = (programs / "lady").is_file()
    if lady:
        shutil.copyfile(programs / "lady", apps / "bin/lady")
        html = b"<!DOCTYPE html><!--" + b"x" * 98307 + b"--><h1>LibWeb streamed &amp; parsed AppFS</h1>"
        (apps / "share/document.html").write_bytes(html)
    disk = tmp / "boot.img"
    subprocess.run([sys.executable, ROOT / "scripts/build-image.py", disk, "--build", build,
                    "--appdir", apps], check=True)

    def boot(name):
        return vm_type(disk, build / "appfs-test", name=name, memory=256, qemu="qemu-system-x86_64",
                       cpu="host" if kvm else "max", extra_args=["-accel", "kvm" if kvm else "tcg", "-nic", "none"])

    with boot("stream") as vm:
        vm.shell("programs", "/share/data.txt")
        vm.shell("run wc /share/data.txt", f"{lines} {lines*3} {len(data)} /share/data.txt")
        vm.wait_text("ELF64: exit 0")
        if lady:
            offset = len(vm.log())
            vm.shell("run lady /share/document.html", "LibWeb streamed & parsed AppFS")
            vm.wait_text("ELF64: exit 0", start=offset)

    # Damage a payload byte only. The directory must still mount, while
    # validation must stop the kernel from executing the changed program.
    with disk.open("r+b") as image:
        image.seek(BASE)
        count = appfs.HEADER.unpack(image.read(SECTOR))[1]
        records = list(appfs.ENTRY.iter_unpack(image.read(count * appfs.ENTRY.size)))
        wc = next(row for row in records if row[0].rstrip(b"\0") == b"/bin/wc")
        image.seek(wc[2] * SECTOR)
        image.write(b"!")
    with boot("corrupt") as vm:
        vm.shell("run wc /share/data.txt", "Executable read or CRC failed")
        check("ELF64: started /bin/wc" not in vm.log(), "kernel launched a corrupt program")
    print("PASS: guest streaming and executable corruption checks" + (" including LibWeb" if lady else ""))


with tempfile.TemporaryDirectory(prefix="vibeos-appfs-") as temp:
    tmp = Path(temp)
    base = tmp / "system.img"
    image = tmp / "apps.img"
    root = tmp / "appdir"
    (root / "bin").mkdir(parents=True)
    files = {"/bin/a": bytes(range(256)) * 8193, "/empty": b"", "/res Space": b"abc\0def",
             "/" + "x" * 238: b"long path", "/.hidden": b"hidden"}
    files.update({f"/bin/{i:02d}": bytes([i]) * (500 + i) for i in range(34)})
    for name, data in files.items():
        (root / name[1:]).write_bytes(data)
    with base.open("wb") as f:
        f.truncate(BASE)
        for offset in (0, 2048 * SECTOR, 8192 * SECTOR, 196608 * SECTOR, BASE - 16):
            f.seek(offset)
            f.write(b"VibeOS data!")
    before = digest(base, BASE)
    cli(base, image, root)
    check(digest(base, BASE) == before == digest(image, BASE), "all original sectors retained")
    appfs.validate(image)
    with image.open("rb") as disk:
        disk.seek(BASE)
        contents = disk.read()
    read_checks(library(tmp), contents, files)
    saved_digest = digest(image, image.stat().st_size)
    cli(base, image, root, success=False)
    cli(base, base, root, success=False)
    check(saved_digest == digest(image, image.stat().st_size), "saved disk intact")
    invalid = tmp / "invalid"
    invalid.mkdir()
    rejects(appfs.pack, image, invalid)
    link = invalid / "shortcut"
    link.symlink_to(base)
    rejects(appfs.pack, image, invalid)
    link.unlink()
    (invalid / "bad\nname").touch()
    rejects(appfs.pack, image, invalid)
    (invalid / "bad\nname").unlink()
    (invalid / ("a" * 239)).touch()
    rejects(appfs.pack, image, invalid)
    (invalid / ("a" * 239)).unlink()
    with (invalid / "huge").open("wb") as f:
        f.truncate(1 << 32)
    rejects(appfs.pack, image, invalid)
    with image.open("rb") as disk:
        disk.seek(BASE)
        check(disk.read() == contents, "packing failures retain existing application volume")
    for relative in (1, SECTOR + 10, len(contents) - 512):
        with image.open("r+b") as disk:
            disk.seek(BASE + relative)
            disk.write(bytes([contents[relative] ^ 1]))
        rejects(appfs.validate, image)
        rejects(appfs.pack, image, root)
        with image.open("r+b") as disk:
            disk.seek(BASE + relative)
            disk.write(contents[relative:relative+1])
    # Replacing with a smaller volume also drops trailing sectors of old files.
    small = tmp / "small"
    small.mkdir()
    (small / "zero").touch()
    check(appfs.pack(image, small) == 1, "repack existing image")
    check(image.stat().st_size == BASE + 2 * SECTOR, "repack truncation")
    appfs.validate(image)
    check(digest(image, BASE) == before, "repack retains system, filesystem, saves")
    with image.open("ab") as disk:
        disk.write(bytes(SECTOR))
    rejects(appfs.validate, image)
    rejects(appfs.pack, image, root)

print(f"PASS: {checks} AppFS packing, preservation, streaming, integrity and rejection checks")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guest", type=Path, metavar="BUILD_DIR")
    args = parser.parse_args()
    if args.guest:
        with tempfile.TemporaryDirectory(prefix="vibeos-appfs-guest-") as guest_dir:
            guest_checks(Path(guest_dir), args.guest)
