#!/usr/bin/env python3
"""Compare the guest password verifier with hashlib and simulate IDE faults."""

import hashlib
from pathlib import Path
import subprocess
import tempfile


def test_accounts():
    root = Path(__file__).resolve().parents[1]
    expected = hashlib.pbkdf2_hmac("sha256", (b"1234567890" * 7)[:64], bytes(range(32)), 600000)
    with tempfile.TemporaryDirectory(prefix="vibe-accounts-") as folder:
        exe = Path(folder) / "accounts-check"
        subprocess.run([
            "gcc", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
            "-Ithird_party/bearssl/inc", "-Ithird_party/bearssl/src",
            "-DEXPECTED_DIGEST=" + ",".join(map(str, expected)),
            "tests/accounts-check.c", "third_party/bearssl/src/hash/sha2small.c",
            "third_party/bearssl/src/codec/dec32be.c", "third_party/bearssl/src/codec/enc32be.c",
            "third_party/bearssl/src/mac/hmac.c", "-o", exe,
        ], cwd=root, check=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    test_accounts()
