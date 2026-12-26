#!/usr/bin/env python3
"""Check guest HTTP framing and request construction with host sanitizers."""
import gzip
from pathlib import Path
import subprocess
import tempfile
import zlib

root = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory(prefix="vibe-http-") as tmp:
    tmp = Path(tmp)
    (tmp / 'runtime.h').write_text(
        '#include <stdint.h>\n#include <string.h>\n#include <strings.h>\n'
        '#include <ctype.h>\n#include <stdio.h>\n')
    exe = tmp / 'check-http'
    subprocess.run([
        'gcc', '-O1', '-g', '-Wall', '-Wextra', '-Wno-attributes', '-Wno-unused-function',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-fsanitize=address,undefined',
        '-I' + str(tmp), '-Ikernel/net', '-Ithird_party/lwip/src/include', '-Ithird_party/bearssl/inc',
        'kernel/net/tests/http-test.c', 'kernel/net/cookies.c', 'kernel/net/picture.c', '-o', exe
    ], cwd=root, check=True)
    data = bytes(range(256)) * 512
    gz = gzip.compress(data)
    zl = zlib.compress(data)
    examples = [gz, gzip.compress(data[:256]) + gzip.compress(data[256:]), zl,
                zl[2:-4], gzip.compress(data + b'x'), gz[:-4], zl + b'x',
                zl[:-1] + bytes([zl[-1] ^ 1])]
    files = []
    for i, payload in enumerate(examples):
        files.append(tmp / str(i))
        files[-1].write_bytes(payload)
    subprocess.run([exe, *files], check=True)
