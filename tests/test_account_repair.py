#!/usr/bin/env python3
"""Exercise the manual account marker repair on synthetic, disposable images."""
import fcntl
import hashlib
from pathlib import Path
import stat
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "scripts/account-repair.py"
SECTOR = 512
BASE = 128 * 1024 * 1024
FIRST, LAST = 3584, 3711


def write(path, offset, data):
    with path.open("r+b") as f:
        f.seek(offset)
        f.write(data)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").digest()


def record(number, previous, name):
    # Fixtures contain placeholder verifier bytes. The tool must never
    # need to derive, replace, or display the verifier.
    data = bytearray(480)
    data[:8] = b"VIBEACC\x01"
    struct.pack_into("<II", data, 8, number, 600000)
    data[16:48] = previous
    data[48:48 + len(name)] = name
    data[72:104] = bytes([number]) * 32
    data[104:136] = b"private synthetic verifier".ljust(32, b"!")
    return data + hashlib.sha256(data).digest()


def journal(count, prefix=512):
    image = bytearray(128 * SECTOR)
    previous = bytes(32)
    for idx, name in enumerate((b"TestUser", b"B.c-1_2", b"Third")[:count]):
        rec = record(idx + 1, previous, name)
        previous = rec[-32:]
        image[idx * SECTOR:(idx + 1) * SECTOR] = rec
        marker = b"VIBECMT\x01" + struct.pack("<I", idx + 1) + bytes(468) + previous
        n = prefix if idx == count - 1 else SECTOR
        offset = (127 - idx) * SECTOR
        image[offset:offset + n] = marker[:n]
    return image


def invoke(src, dst, success=False):
    p = subprocess.run([sys.executable, "-B", "-O", TOOL, "--offline-copy", src, "--output", dst],
                       capture_output=True, timeout=20)
    assert (p.returncode == 0) == success, (p.stdout, p.stderr)
    assert b"TestUser" not in p.stdout + p.stderr and b"private synthetic" not in p.stdout + p.stderr


def test_repair():
    with tempfile.TemporaryDirectory(prefix="vibe-marker-") as folder:
        tmp = Path(folder)
        src, dst = tmp / "copy.img", tmp / "recovered.img"
        with src.open("wb") as disk:
            disk.truncate(BASE)
        write(src, 510, b"\x55\xaa")
        write(src, 9 * SECTOR - 24, struct.pack("<8sIIII", b"VBKSPAN1", 28, 2032, 4096, 8191))
        for lba in (2048, 2600, FIRST - 1, LAST + 1, 8192, 196608, 262143):
            write(src, lba * SECTOR, b"preserve" + lba.to_bytes(4, "little"))
        # Include a real AppFS extension in the byte-preservation checks.
        appdir = tmp / "apps"
        appdir.mkdir()
        (appdir / "fixture").write_bytes(b"application contents")
        subprocess.run([sys.executable, "-B", ROOT / "scripts/appfs.py", src, tmp / "with-apps.img",
                        "--appdir", appdir], check=True, capture_output=True)
        src = tmp / "with-apps.img"
        for count, length in ((1, 0), (2, 250), (3, 493)):
            write(src, FIRST * SECTOR, journal(count))
            expected = digest(src)
            write(src, FIRST * SECTOR, journal(count, length))
            unchanged = digest(src)
            invoke(src, dst, True)
            assert digest(src) == unchanged and digest(dst) == expected
            assert stat.S_IMODE(dst.stat().st_mode) == 0o600
            invoke(dst, tmp / "again.img")
            assert not (tmp / "again.img").exists()
            dst.unlink()

        def refuse(data):
            write(src, FIRST * SECTOR, data)
            invoke(src, dst)
            assert not dst.exists()
            with src.open("rb") as disk:
                disk.seek(FIRST * SECTOR)
                assert disk.read(len(data)) == data

        refuse(journal(0))
        refuse(journal(3))
        # Unexpected data, record damage, earlier marker damage and a
        # non-prefix item in the candidate marker all preclude repair.
        for sector, byte in ((0, 105), (1, 485), (50, 300), (127, 0), (126, 500), (125, 300)):
            invalid = journal(3, 12)
            invalid[sector * SECTOR + byte] ^= 0x04
            refuse(invalid)
        for sector in (0, 1, 2, 127):
            invalid = journal(3, 0)
            invalid[sector * SECTOR:(sector + 1) * SECTOR] = bytes(SECTOR)
            refuse(invalid)
        for offset, replacement in ((0, b"!"), (8, b"\x07"), (12, b"\x00"), (16, b"\xff"),
                                    (48, b"testuser"), (48, b"abc\x00X"), (48, b"x" * 21),
                                    (72, bytes(32)), (72, b"\x01" * 32), (104, bytes(32)), (310, b"#")):
            # Even a matching checksum cannot legitimize a malformed record.
            invalid = journal(2, 0)
            start = SECTOR + offset
            invalid[start:start + len(replacement)] = replacement
            invalid[992:1024] = hashlib.sha256(invalid[512:992]).digest()
            refuse(invalid)

        write(src, FIRST * SECTOR, journal(1, 0))
        invoke(src, src)
        with src.open("r+b") as held:
            fcntl.lockf(held.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            invoke(src, dst)
            assert not dst.exists()
        invoke(src, src.with_suffix(".raw"))  # same sidecar lock
        dst.write_bytes(b"occupied")
        invoke(src, dst)
        assert dst.read_bytes() == b"occupied"
        dst.unlink()
        dst.symlink_to(tmp / "missing")
        invoke(src, dst)
        assert dst.is_symlink() and not (tmp / "missing").exists()
        dst.unlink()
        alias = tmp / "alias.img"
        alias.symlink_to(src)
        invoke(alias, dst)
        alias.unlink()
        alias.hardlink_to(src)
        invoke(alias, dst)
        alias.unlink()
        src.with_suffix(".vmx").touch()
        invoke(src, dst)
        src.with_suffix(".vmx").unlink()
        write(src, 510, bytes(2))
        invoke(src, dst)
        write(src, 510, b"\x55\xaa")
        write(src, 9 * SECTOR - 8, bytes(4))
        invoke(src, dst)
        write(src, 9 * SECTOR - 8, struct.pack("<I", 4096))
        write(src, BASE + SECTOR, b"?")
        invoke(src, dst)  # corrupt AppFS
        assert not dst.exists() and not list(tmp.glob(".vibe-repair-*"))
        print("PASS offline marker repair, exact image preservation and refusal checks")


if __name__ == "__main__":
    test_repair()
