#!/usr/bin/env python3
"""Package and verify VibeOS .vku kernel update bundles (magic 'VBEKU001').

Format (little-endian, 64-byte header followed by raw kernel.bin payload):
  +0   char[8]  magic           = "VBEKU001"
  +8   u32      format_version  = 1
  +12  u32      flags           = 0
  +16  u32      payload_bytes   = 1 .. 6127 * 512
  +20  u32      payload_crc32   = IEEE 802.3 CRC-32 of payload bytes
  +24  char[24] version         = NUL-terminated ASCII version string (<=23 chars)
  +48  u32      min_boot_ver    = 1
  +52  u32      build_timestamp = Unix epoch seconds (low 32 bits)
  +56  u32      reserved        = 0
  +60  u32      header_crc32    = IEEE 802.3 CRC-32 of bytes 0..59
  +64  u8[]     payload         = raw kernel.bin bytes
"""
import argparse
import os
from pathlib import Path
import struct
import sys
import tempfile
import time
import zlib

SECTOR = 512
HEAD_SECTORS = 2048 - 16
TAIL_SECTORS = 8191 - 4096
MAX_KERNEL_SECTORS = HEAD_SECTORS + TAIL_SECTORS  # 6127 sectors (3,137,024 B)
MAX_KERNEL_BYTES = MAX_KERNEL_SECTORS * SECTOR

VKU_MAGIC = b"VBEKU001"
VKU_FORMAT_VERSION = 1
VKU_MIN_BOOT_VER = 1
VKU_HEADER_BODY = struct.Struct("<8sIIII24sIII")  # 60 bytes
VKU_HEADER_FULL = struct.Struct("<8sIIII24sIIII")  # 64 bytes
assert VKU_HEADER_BODY.size == 60
assert VKU_HEADER_FULL.size == 64


def crc32_ieee(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def encode_version(version: str) -> bytes:
    try:
        raw = version.encode("ascii")
    except UnicodeEncodeError as exc:
        raise ValueError(f"version must be ASCII: {exc}") from exc
    if not raw or len(raw) > 23:
        raise ValueError("version must be 1..23 ASCII characters")
    if any(b < 32 or b > 126 for b in raw):
        raise ValueError("version must contain only printable ASCII characters")
    return raw.ljust(24, b"\0")


def pack_vku(payload: bytes, version: str, timestamp: int | None = None, flags: int = 0) -> bytes:
    if not payload:
        raise ValueError("kernel payload is empty")
    if len(payload) > MAX_KERNEL_BYTES:
        raise ValueError(
            f"kernel payload {len(payload)} bytes exceeds boot extent limit "
            f"({MAX_KERNEL_BYTES} bytes / {MAX_KERNEL_SECTORS} sectors)"
        )
    ver_field = encode_version(version)
    ts = int(time.time() if timestamp is None else timestamp) & 0xFFFFFFFF
    payload_crc = crc32_ieee(payload)
    body = VKU_HEADER_BODY.pack(
        VKU_MAGIC,
        VKU_FORMAT_VERSION,
        flags & 0xFFFFFFFF,
        len(payload),
        payload_crc,
        ver_field,
        VKU_MIN_BOOT_VER,
        ts,
        0,
    )
    header_crc = crc32_ieee(body)
    return body + struct.pack("<I", header_crc) + payload


def inspect_vku(bundle: bytes) -> dict:
    if len(bundle) < VKU_HEADER_FULL.size:
        raise ValueError(f"bundle too small ({len(bundle)} bytes < 64)")
    (
        magic,
        fmt_ver,
        flags,
        payload_bytes,
        payload_crc,
        ver_raw,
        min_boot_ver,
        timestamp,
        reserved,
        header_crc,
    ) = VKU_HEADER_FULL.unpack_from(bundle, 0)
    if magic != VKU_MAGIC:
        raise ValueError(f"bad VKU magic: {magic!r}")
    if fmt_ver != VKU_FORMAT_VERSION:
        raise ValueError(f"unsupported VKU format_version: {fmt_ver}")
    if reserved != 0:
        raise ValueError(f"non-zero reserved header field: {reserved}")
    calc_hcrc = crc32_ieee(bundle[:60])
    if header_crc != calc_hcrc:
        raise ValueError(
            f"header CRC-32 mismatch: header=0x{header_crc:08x}, actual=0x{calc_hcrc:08x}"
        )
    if payload_bytes == 0 or payload_bytes > MAX_KERNEL_BYTES:
        raise ValueError(f"invalid payload_bytes: {payload_bytes}")
    if len(bundle) != VKU_HEADER_FULL.size + payload_bytes:
        raise ValueError(
            f"bundle length mismatch: file={len(bundle)}, expected={64 + payload_bytes}"
        )
    if b"\0" not in ver_raw:
        raise ValueError("version field is not NUL-terminated")
    version = ver_raw.split(b"\0", 1)[0].decode("ascii")
    payload = bundle[VKU_HEADER_FULL.size:]
    calc_pcrc = crc32_ieee(payload)
    if payload_crc != calc_pcrc:
        raise ValueError(
            f"payload CRC-32 mismatch: header=0x{payload_crc:08x}, actual=0x{calc_pcrc:08x}"
        )
    return {
        "format_version": fmt_ver,
        "flags": flags,
        "payload_bytes": payload_bytes,
        "sectors": (payload_bytes + SECTOR - 1) // SECTOR,
        "payload_crc32": payload_crc,
        "header_crc32": header_crc,
        "version": version,
        "min_boot_ver": min_boot_ver,
        "build_timestamp": timestamp,
    }


def write_atomic(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name + ".", delete=False) as tmp:
        tmp_path = Path(tmp.name)
        tmp.write(data)
        tmp.flush()
        os.fsync(tmp.fileno())
    try:
        tmp_path.replace(path)
    finally:
        tmp_path.unlink(missing_ok=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Build or inspect VibeOS .vku kernel update bundles.")
    parser.add_argument("kernel", nargs="?", type=Path, help="Input kernel.bin path")
    parser.add_argument("output", nargs="?", type=Path, help="Output .vku bundle path")
    parser.add_argument("--version", default=None, help="ASCII version string (1..23 chars)")
    parser.add_argument("--timestamp", type=int, default=None, help="Override 32-bit build timestamp")
    parser.add_argument("--verify", action="store_true", help="Re-read and verify output after writing")
    parser.add_argument("--inspect", type=Path, help="Inspect and CRC-verify an existing .vku bundle")
    args = parser.parse_args(argv)

    if args.inspect is not None:
        try:
            info = inspect_vku(args.inspect.read_bytes())
        except (OSError, ValueError) as exc:
            print(f"build-vku: FAIL: {exc}", file=sys.stderr)
            return 1
        print(
            f"OK {args.inspect}: version={info['version']!r} "
            f"payload={info['payload_bytes']}B ({info['sectors']} sec) "
            f"payload_crc=0x{info['payload_crc32']:08x} header_crc=0x{info['header_crc32']:08x} "
            f"ts={info['build_timestamp']}"
        )
        return 0

    if args.kernel is None or args.output is None:
        parser.error("provide <kernel.bin> <output.vku> or --inspect <bundle.vku>")

    try:
        payload = args.kernel.read_bytes()
        version = args.version or f"vibeos-{crc32_ieee(payload):08x}"
        bundle = pack_vku(payload, version=version, timestamp=args.timestamp)
        write_atomic(args.output, bundle)
        info = inspect_vku(args.output.read_bytes() if args.verify else bundle)
    except (OSError, ValueError) as exc:
        print(f"build-vku: error: {exc}", file=sys.stderr)
        return 1

    print(
        f"{args.output}: {len(bundle):,} bytes, version={info['version']!r}, "
        f"kernel={info['payload_bytes']:,}B ({info['sectors']} sec), "
        f"crc32=0x{info['payload_crc32']:08x}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
