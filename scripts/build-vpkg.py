#!/usr/bin/env python3
"""Build VibeOS .vpkg packages (VPKG0001) and /share/repo/ repositories.

Binary .vpkg format (little-endian, IEEE CRC-32):
  Header (256 bytes):
    magic[8]       = b"VPKG0001"
    name[24]       = lowercase [a-z0-9_-], NUL-terminated
    version[16]    = ASCII version string (e.g. "1.0.0"), NUL-terminated
    category[16]   = ASCII category (e.g. "utility"), NUL-terminated
    depends[32]    = comma-separated dependency package names, NUL-terminated
    summary[96]    = ASCII summary, NUL-terminated
    payload_bytes  = uint32 (64..524288)
    payload_crc32  = uint32 (IEEE CRC-32 of ELF64 payload)
    reserved[52]   = zero bytes
    header_crc32   = uint32 (IEEE CRC-32 of first 252 header bytes)
  Payload (payload_bytes):
    Static x86-64 ELF64 executable starting with b"\\x7fELF\\x02\\x01".

Subcommands:
  pack    <elf64> <out.vpkg> --name NAME --version VER --category CAT [--depends DEPS] [--summary TEXT]
  inspect <file.vpkg>
  repo    <bin_dir> <repo_dir> [--extra NAME:VER:CAT:DEPS:SUMMARY:ELF_PATH ...]
"""
import argparse
import os
from pathlib import Path
import re
import struct
import sys
import tempfile
import zlib

MAGIC = b"VPKG0001"
HEADER_STRUCT = struct.Struct("<8s24s16s16s32s96sII52sI")
assert HEADER_STRUCT.size == 256

MIN_PAYLOAD = 64
MAX_PAYLOAD = 524288  # 512 KiB

NAME_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,22}$")


def crc32_ieee(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _encode_field(label: str, value: str, max_bytes: int, allow_empty: bool = False) -> bytes:
    if not allow_empty and not value:
        raise ValueError(f"{label} must not be empty")
    if "|" in value:
        raise ValueError(f"{label} must not contain '|' (index separator): {value!r}")
    try:
        raw = value.encode("ascii")
    except UnicodeEncodeError as exc:
        raise ValueError(f"{label} must be printable ASCII: {value!r}") from exc
    if any(b < 32 or b > 126 for b in raw):
        raise ValueError(f"{label} contains non-printable ASCII: {value!r}")
    if len(raw) >= max_bytes:
        raise ValueError(f"{label} exceeds {max_bytes - 1} bytes: {value!r}")
    return raw.ljust(max_bytes, b"\0")


def _validate_name(name: str) -> str:
    if not NAME_RE.match(name):
        raise ValueError(
            f"Invalid package name {name!r}: must match ^[a-z0-9][a-z0-9_-]{{0,22}}$"
        )
    return name


def _validate_depends(depends: str, self_name: str) -> str:
    if not depends.strip():
        return ""
    cleaned = []
    for part in depends.split(","):
        dep = part.strip()
        if not dep:
            raise ValueError(f"Empty dependency entry in {depends!r}")
        _validate_name(dep)
        if dep == self_name:
            raise ValueError(f"Package {self_name!r} cannot depend on itself")
        cleaned.append(dep)
    joined = ",".join(cleaned)
    if len(joined) >= 32:
        raise ValueError(f"depends field exceeds 31 bytes: {joined!r}")
    return joined


def validate_elf64(payload: bytes, label: str = "payload") -> None:
    if len(payload) < MIN_PAYLOAD:
        raise ValueError(f"{label}: too small ({len(payload)} < {MIN_PAYLOAD} bytes)")
    if len(payload) > MAX_PAYLOAD:
        raise ValueError(f"{label}: exceeds 512 KiB limit ({len(payload)} > {MAX_PAYLOAD} bytes)")
    if payload[:4] != b"\x7fELF":
        raise ValueError(f"{label}: missing ELF magic")
    if payload[4] != 2 or payload[5] != 1:
        raise ValueError(f"{label}: expected 64-bit little-endian ELF (class=2, data=1)")
    e_type, e_machine = struct.unpack_from("<HH", payload, 16)
    if e_type != 2 or e_machine != 62:
        raise ValueError(
            f"{label}: expected static x86-64 ET_EXEC (type=2, machine=62), got ({e_type}, {e_machine})"
        )


def build_package_bytes(
    payload: bytes,
    name: str,
    version: str,
    category: str,
    depends: str = "",
    summary: str = "",
    source_label: str = "ELF64",
) -> bytes:
    _validate_name(name)
    depends = _validate_depends(depends, name)
    validate_elf64(payload, source_label)

    name_b = _encode_field("name", name, 24)
    ver_b = _encode_field("version", version, 16)
    cat_b = _encode_field("category", category, 16)
    dep_b = _encode_field("depends", depends, 32, allow_empty=True)
    sum_b = _encode_field("summary", summary, 96, allow_empty=True)

    payload_crc = crc32_ieee(payload)
    reserved = b"\0" * 52

    prefix = HEADER_STRUCT.pack(
        MAGIC, name_b, ver_b, cat_b, dep_b, sum_b, len(payload), payload_crc, reserved, 0
    )[:252]
    header_crc = crc32_ieee(prefix)
    header = prefix + struct.pack("<I", header_crc)
    assert len(header) == 256
    return header + payload


def parse_and_verify_package(data: bytes) -> dict:
    if len(data) < HEADER_STRUCT.size:
        raise ValueError("Package shorter than 256-byte header")
    (
        magic,
        name_b,
        ver_b,
        cat_b,
        dep_b,
        sum_b,
        payload_bytes,
        payload_crc,
        reserved,
        header_crc,
    ) = HEADER_STRUCT.unpack_from(data, 0)

    if magic != MAGIC:
        raise ValueError(f"Invalid magic {magic!r} (expected {MAGIC!r})")
    calc_hdr_crc = crc32_ieee(data[:252])
    if header_crc != calc_hdr_crc:
        raise ValueError(f"Header CRC-32 mismatch: header=0x{header_crc:08x}, actual=0x{calc_hdr_crc:08x}")
    if any(reserved):
        raise ValueError("Non-zero reserved bytes in header")
    if len(data) != HEADER_STRUCT.size + payload_bytes:
        raise ValueError(
            f"Size mismatch: file={len(data)} bytes, expected {HEADER_STRUCT.size + payload_bytes}"
        )

    payload = data[HEADER_STRUCT.size:]
    validate_elf64(payload, "package payload")
    calc_pay_crc = crc32_ieee(payload)
    if payload_crc != calc_pay_crc:
        raise ValueError(
            f"Payload CRC-32 mismatch: header=0x{payload_crc:08x}, actual=0x{calc_pay_crc:08x}"
        )

    def _decode(raw: bytes) -> str:
        nul = raw.find(b"\0")
        if nul < 0:
            raise ValueError("Unterminated ASCII field in header")
        return raw[:nul].decode("ascii")

    name = _validate_name(_decode(name_b))
    version = _decode(ver_b)
    category = _decode(cat_b)
    depends = _decode(dep_b)
    summary = _decode(sum_b)

    return {
        "name": name,
        "version": version,
        "category": category,
        "depends": depends,
        "summary": summary,
        "payload_bytes": payload_bytes,
        "payload_crc32": payload_crc,
        "header_crc32": header_crc,
    }


def _atomic_write(path: Path, content: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name + ".", delete=False) as tmp:
        tmp.write(content)
        tmp.flush()
        os.fsync(tmp.fileno())
        tmp_path = Path(tmp.name)
    try:
        os.chmod(tmp_path, 0o644)
        tmp_path.replace(path)
    except Exception:
        tmp_path.unlink(missing_ok=True)
        raise


def cmd_pack(args: argparse.Namespace) -> int:
    payload = args.elf.read_bytes()
    pkg = build_package_bytes(
        payload=payload,
        name=args.name,
        version=args.version,
        category=args.category,
        depends=args.depends,
        summary=args.summary,
        source_label=str(args.elf),
    )
    info = parse_and_verify_package(pkg)
    _atomic_write(args.output, pkg)
    print(
        f"vpkg: packed {args.output} ({info['name']} v{info['version']}, "
        f"{info['payload_bytes']} B, crc=0x{info['payload_crc32']:08x})"
    )
    return 0


def cmd_inspect(args: argparse.Namespace) -> int:
    data = args.package.read_bytes()
    info = parse_and_verify_package(data)
    print(f"File:       {args.package} ({len(data)} bytes)")
    print(f"Magic:      VPKG0001 (header CRC 0x{info['header_crc32']:08x} OK)")
    print(f"Name:       {info['name']}")
    print(f"Version:    {info['version']}")
    print(f"Category:   {info['category']}")
    print(f"Depends:    {info['depends'] or 'none'}")
    print(f"Summary:    {info['summary']}")
    print(f"Payload:    {info['payload_bytes']} bytes (CRC 0x{info['payload_crc32']:08x} OK, ELF64 OK)")
    return 0


def _pick_elf(bin_dir: Path, candidates: list[str], avoid: Path | None = None) -> Path | None:
    fallback = None
    for cand in candidates:
        p = bin_dir / cand
        if p.is_file():
            try:
                validate_elf64(p.read_bytes(), str(p))
            except ValueError:
                continue
            if avoid is not None and p.resolve() == avoid.resolve():
                if fallback is None:
                    fallback = p
                continue
            return p
    return fallback


def _version_sort_key(ver: str) -> tuple:
    parts = []
    for tok in re.split(r"(\d+)", ver):
        if tok.isdigit():
            parts.append((0, int(tok), ""))
        elif tok:
            parts.append((1, 0, tok))
    return tuple(parts)


def cmd_repo(args: argparse.Namespace) -> int:
    bin_dir: Path = args.bin_dir
    repo_dir: Path = args.repo_dir
    if not bin_dir.is_dir():
        raise OSError(f"Binary directory not found: {bin_dir}")

    specs = []

    # Default curated sample repository exercising install, upgrade, dependency, and /bin/ overlay.
    vhello_elf = _pick_elf(bin_dir, ["probe", "file", "wc", "hash", "sysdiag"])
    if vhello_elf is None:
        raise OSError(f"No valid x86-64 ELF64 binaries found in {bin_dir}")

    specs.append(
        {
            "filename": "vhello.vpkg",
            "name": "vhello",
            "version": "1.0.0",
            "category": "utility",
            "depends": "",
            "summary": "VibeOS package manager demo utility (v1.0.0)",
            "elf": vhello_elf,
        }
    )

    vhello2_elf = _pick_elf(bin_dir, ["file", "wc", "probe", "hash"], avoid=vhello_elf)
    if vhello2_elf is not None:
        specs.append(
            {
                "filename": "vhello-2.vpkg",
                "name": "vhello",
                "version": "2.0.0",
                "category": "utility",
                "depends": "",
                "summary": "VibeOS package manager demo utility (v2.0.0 upgrade)",
                "elf": vhello2_elf,
            }
        )

    vsysinfo_elf = _pick_elf(bin_dir, ["sysdiag", "bench64", "probe"])
    if vsysinfo_elf is not None:
        specs.append(
            {
                "filename": "vsysinfo.vpkg",
                "name": "vsysinfo",
                "version": "1.0.0",
                "category": "system",
                "depends": "",
                "summary": "System telemetry and /proc diagnostics utility",
                "elf": vsysinfo_elf,
            }
        )

    vhash_elf = _pick_elf(bin_dir, ["hash", "hex", "wc"])
    if vhash_elf is not None:
        specs.append(
            {
                "filename": "vhash.vpkg",
                "name": "vhash",
                "version": "1.0.0",
                "category": "utility",
                "depends": "vhello",
                "summary": "SHA-256 and CRC-32 hashing toolkit (depends on vhello)",
                "elf": vhash_elf,
            }
        )

    wc_elf = _pick_elf(bin_dir, ["wc"])
    if wc_elf is not None:
        specs.append(
            {
                "filename": "wc.vpkg",
                "name": "wc",
                "version": "2.0.0",
                "category": "utility",
                "depends": "",
                "summary": "Word, line, and byte counter (overlay upgrade)",
                "elf": wc_elf,
            }
        )

    for extra in args.extra or []:
        parts = extra.split(":", 5)
        if len(parts) != 6:
            raise ValueError(
                f"Invalid --extra spec {extra!r}; expected NAME:VER:CAT:DEPS:SUMMARY:ELF_PATH"
            )
        e_name, e_ver, e_cat, e_deps, e_sum, e_elf = parts
        _validate_name(e_name)
        e_path = Path(e_elf)
        filename = f"{e_name}.vpkg"
        if any(s["filename"] == filename for s in specs):
            safe_ver = re.sub(r"[^a-z0-9_-]", "-", e_ver.lower())
            filename = f"{e_name}-{safe_ver}.vpkg"
        specs.append(
            {
                "filename": filename,
                "name": e_name,
                "version": e_ver,
                "category": e_cat,
                "depends": e_deps,
                "summary": e_sum,
                "elf": e_path,
            }
        )

    repo_dir.mkdir(parents=True, exist_ok=True)
    expected_files = {"index.txt"}
    index_rows = []

    for spec in specs:
        elf_path: Path = spec["elf"]
        payload = elf_path.read_bytes()
        pkg = build_package_bytes(
            payload=payload,
            name=spec["name"],
            version=spec["version"],
            category=spec["category"],
            depends=spec["depends"],
            summary=spec["summary"],
            source_label=str(elf_path),
        )
        info = parse_and_verify_package(pkg)
        out_path = repo_dir / spec["filename"]
        _atomic_write(out_path, pkg)
        expected_files.add(spec["filename"])
        index_rows.append(
            (
                info["name"],
                info["version"],
                info["category"],
                info["payload_bytes"],
                info["depends"],
                spec["filename"],
                info["summary"],
            )
        )

    # Remove stale .vpkg artifacts from previous repo builds so AppFS stays canonical.
    for existing in repo_dir.iterdir():
        if existing.is_file() and existing.suffix == ".vpkg" and existing.name not in expected_files:
            existing.unlink()

    index_rows.sort(key=lambda r: (r[0], _version_sort_key(r[1]), r[5]))
    lines = [
        "# VibeOS Package Repository Index (VPKG0001)",
        "# name|version|category|payload_bytes|depends|file|summary",
    ]
    for name, ver, cat, size, deps, fname, summary in index_rows:
        lines.append(f"{name}|{ver}|{cat}|{size}|{deps}|{fname}|{summary}")
    index_bytes = ("\n".join(lines) + "\n").encode("ascii")
    _atomic_write(repo_dir / "index.txt", index_bytes)

    print(f"vpkg: built repo {repo_dir} with {len(index_rows)} package(s)")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    p_pack = sub.add_parser("pack", help="Pack an ELF64 binary into a CRC-32-verified .vpkg file")
    p_pack.add_argument("elf", type=Path, help="Input x86-64 ELF64 executable")
    p_pack.add_argument("output", type=Path, help="Output .vpkg file path")
    p_pack.add_argument("--name", required=True, help="Package name (lowercase [a-z0-9_-])")
    p_pack.add_argument("--version", required=True, help="Package version (e.g. 1.0.0)")
    p_pack.add_argument("--category", default="utility", help="Package category (e.g. utility, system)")
    p_pack.add_argument("--depends", default="", help="Optional comma-separated dependency package names")
    p_pack.add_argument("--summary", default="", help="Short package description")
    p_pack.set_defaults(func=cmd_pack)

    p_inspect = sub.add_parser("inspect", help="Validate and inspect a .vpkg file")
    p_inspect.add_argument("package", type=Path, help="Input .vpkg file")
    p_inspect.set_defaults(func=cmd_inspect)

    p_repo = sub.add_parser("repo", help="Build /share/repo/ (index.txt + sample .vpkg bundles)")
    p_repo.add_argument("bin_dir", type=Path, help="Directory containing built VibeOS ELF64 binaries")
    p_repo.add_argument("repo_dir", type=Path, help="Output repository directory (e.g. build/appdir/share/repo)")
    p_repo.add_argument(
        "--extra",
        action="append",
        help="Additional package spec: NAME:VERSION:CATEGORY:DEPENDS:SUMMARY:ELF_PATH",
    )
    p_repo.set_defaults(func=cmd_repo)

    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except (OSError, ValueError) as exc:
        print(f"build-vpkg: error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
