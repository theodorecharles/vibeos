#!/usr/bin/env python3
"""Thorough, bug-hunting end-to-end QEMU verification runner for ALL VibeOS ELF64 binaries.

Boots a private disposable copy of --image (default: build/antigravity/vibeos.img;
NEVER modifies the source image!) in qemu-system-x86_64 with Intel HDA audio enabled:
    -audiodev none,id=vibe -device intel-hda -device hda-output,audiodev=vibe

What it verifies:
  1. Boot health (AppFS mounted, ELF64 runtime ready, zero kernel faults).
  2. Dynamic discovery of every installed /bin/* binary via `programs` (plus
     batched `run file` fallback if AppFS has >128 entries and `programs` truncates),
     cross-checked against the complete curated catalog of all 54 ArtCraft & Vibe
     Studio GUI apps and 24 CLI/system/compiler binaries, warning on any missing binary.
  3. For EVERY graphical ArtCraft & Vibe studio app:
       - Runs `run <app> --self-test`
       - Asserts `<app>: OK`, `ELF64: exit 0`, and zero `KERNEL FAULT` / `ELF64: fault` /
         `ELF64: timed out`
       - Periodically cleans up `/home/user/*-test.*` (and any newly created test files)
         every 8 apps via batched `rm` so VibeFS's 64-node limit (`FS_MAX_NODES = 64`)
         is NEVER exceeded!
  4. For EVERY installed CLI/system/compiler binary (unless --studio-only) and any
     extra dynamically discovered /bin/* binary:
       - Executes a real functional smoke test (including Ring-3 fault isolation for
         `fault` and preemption/cancellation for `spin`).
  5. Optional --gui-sample (or --gui-apps): launches a representative set of graphical
     studio apps live, saves PPM + PNG screenshots into --output, validates non-blank
     multi-color canvas pixels, and exits cleanly with Esc.
  6. Prints a crisp PASS/FAIL summary table, writes result.json into --output (even on
     failures), verifies the source disk image was untouched, and exits non-zero if
     ANY single app fails.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import struct
import sys
import tempfile
import time
import zlib

DEFAULT_IMAGE = "build/antigravity/vibeos.img"
DEFAULT_OUTPUT = "build/antigravity/all-apps-qa"
DEFAULT_MEMORY_MIB = 512
DEFAULT_TIMEOUT_S = 30.0
DEFAULT_CLEANUP_EVERY = 8

HDA_AUDIO_ARGS: tuple[str, ...] = (
    "-audiodev", "none,id=vibe",
    "-device", "intel-hda",
    "-device", "hda-output,audiodev=vibe",
)

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


# Complete curated catalog of all 54 graphical ArtCraft & Vibe Studio ELF64 apps.
# Every one supports `run <app> --self-test` printing `<app>: OK` and exiting 0.
STUDIO_APPS: tuple[str, ...] = (
    # ArtCraft Creative Suite (20)
    "artcraft",
    "photocraft",
    "vectorcraft",
    "gridcraft",
    "wordcraft",
    "deckcraft",
    "soundcraft",
    "cadcraft",
    "solidcraft",
    "anicraft",
    "figcraft",
    "designcraft",
    "effectcraft",
    "lightcraft",
    "texturecraft",
    "materialcraft",
    "filmcraft",
    "pdfcraft",
    "craftanything",
    "artsuite",
    # Vibe Studio, Science, Arcade, Dev, Audio & 3D Apps (34)
    "vibebox",
    "planetarium",
    "circuitlab",
    "vibeplot",
    "vibechess",
    "vibechem",
    "vibephysics",
    "vibetracer",
    "chip8",
    "vibepiano",
    "hexstudio",
    "vibefractal",
    "vibemaze",
    "vibetype",
    "vibesudoku",
    "vibesfx",
    "vibeforge",
    "vibetracker",
    "vibemind",
    "vibecards",
    "vibeworld",
    "vibefont",
    "vibemines",
    "vibebench",
    "vibe3d",
    "vibecrypto",
    "vibemath",
    "vibecity",
    "viberacer",
    "vibehub",
    "vibedemo",
    "vibemixer",
    "vibedebug",
    "vibethemes",
)

STUDIO_APP_SET: frozenset[str] = frozenset(STUDIO_APPS)


@dataclass(frozen=True)
class CliTestSpec:
    name: str
    command: str
    expect_substrings: tuple[str, ...] = ()
    expect_exit: int = 0
    mode: str = "normal"  # "normal", "fault14", "spin_cancel", "cc_compile"


# Curated catalog of all 24 CLI / system / compiler / harness ELF64 binaries.
CLI_SPECS: tuple[CliTestSpec, ...] = (
    CliTestSpec("wc", "wc /home/user/notes.txt", ("/home/user/notes.txt",), 0),
    CliTestSpec("file", "file /bin/wc", ("ELF64 x86-64 executable",), 0),
    CliTestSpec("probe", "probe", ("memory and syscalls passed",), 0),
    CliTestSpec("fault", "fault", (), 0, mode="fault14"),
    CliTestSpec("spin", "spin", (), 0, mode="spin_cancel"),
    CliTestSpec("cc", "cc", (), 0, mode="cc_compile"),
    CliTestSpec("vibe", "vibe help", ("Vibe 0.1",), 0),
    CliTestSpec("calc", "calc -t", ("calc self-test: PASS",), 0),
    CliTestSpec("cal", "cal 12 2026", ("December 2026",), 0),
    CliTestSpec("grep", "grep -n -i notes /home/user/notes.txt", ("notes",), 0),
    CliTestSpec("sort", "sort /home/user/notes.txt", (), 0),
    CliTestSpec("diff", "diff -q /home/user/notes.txt /home/user/notes.txt", ("are identical",), 0),
    CliTestSpec("hash", "hash --self-test", ("hash: self-test passed",), 0),
    CliTestSpec("hex", "hex -n 32 /bin/wc", ("7f 45 4c 46",), 0),
    CliTestSpec("csv", "csv --help", ("usage:",), 0),
    CliTestSpec("json", "json --help", ("usage:",), 0),
    CliTestSpec("base64", "base64 -e -s VibeOS", ("VmliZU9T",), 0),
    CliTestSpec("compress", "compress --help", ("usage:",), 0),
    CliTestSpec("vpak", "vpak --help", ("usage:",), 0),
    CliTestSpec("units", "units 100 c f", ("212",), 0),
    CliTestSpec("bench64", "bench64 --quick", ("BENCH64 PASS",), 0),
    CliTestSpec("sysdiag", "sysdiag", ("SYSDIAG PASS",), 0),
    CliTestSpec("search64", "search64 notes", ("Total matches:",), 0),
    CliTestSpec("fmt", "fmt -f /home/user/notes.txt", ("Words:",), 0),
)

CLI_BY_NAME: dict[str, CliTestSpec] = {spec.name: spec for spec in CLI_SPECS}
CLI_APP_NAMES: tuple[str, ...] = tuple(spec.name for spec in CLI_SPECS)
ALL_CURATED_APPS: tuple[str, ...] = STUDIO_APPS + CLI_APP_NAMES

# Representative graphical studio apps for --gui-sample across every domain.
DEFAULT_GUI_SAMPLE_APPS: tuple[str, ...] = (
    "artcraft",
    "cadcraft",
    "soundcraft",
    "gridcraft",
    "artsuite",
    "vibebox",
    "planetarium",
    "circuitlab",
    "vibechess",
    "vibefractal",
    "vibe3d",
    "vibehub",
)

# Dark Studio UI reference palette colors (diagnostic metric only).
STUDIO_COLORS: frozenset[tuple[int, int, int]] = frozenset({
    (0x10, 0x14, 0x1d),
    (0x18, 0x1f, 0x2d),
    (0x21, 0x2a, 0x3d),
    (0x0b, 0x0f, 0x17),
    (0x16, 0x1d, 0x2b),
    (0x1e, 0x28, 0x40),
    (0x0d, 0x12, 0x1b),
    (0x38, 0xbd, 0xf8),
    (0xe8, 0xee, 0xf8),
})

KERNEL_FATAL_MARKERS: tuple[str, ...] = (
    "KERNEL FAULT",
    "Triple fault",
)


@dataclass
class AppResult:
    name: str
    kind: str  # "studio", "cli", "extra"
    command: str
    status: str  # "PASS", "FAIL", "ABORTED"
    elapsed_s: float = 0.0
    event: str = ""
    exit_code: int | None = None
    reason: str = ""
    stdout_tail: str = ""


@dataclass
class GuiResult:
    name: str
    status: str  # "PASS", "FAIL", "ABORTED"
    elapsed_s: float = 0.0
    canvas: str = ""
    exit_status: str = ""
    reason: str = ""
    metrics: dict = field(default_factory=dict)
    ppm: str | None = None
    png: str | None = None


def log_msg(msg: str) -> None:
    print(f"[all-apps] {msg}", flush=True)


def parse_batch_spec(raw: str) -> tuple[int, int]:
    m = re.match(r"^\s*(\d+)\s*/\s*(\d+)\s*$", raw)
    if not m:
        raise argparse.ArgumentTypeError(
            f"Invalid --batch value {raw!r}; expected N/M (1-indexed, e.g. 1/4)"
        )
    n, total = int(m.group(1)), int(m.group(2))
    if total < 1 or n < 1 or n > total:
        raise argparse.ArgumentTypeError(
            f"Invalid --batch range {n}/{total}; require 1 <= N <= M and M >= 1"
        )
    return n, total


def apply_batch_slice(items: list, batch: tuple[int, int] | None) -> list:
    if batch is None:
        return list(items)
    n, m = batch
    total = len(items)
    start = (n - 1) * total // m
    end = n * total // m
    return items[start:end]


def parse_ppm(data: bytes) -> tuple[int, int, bytes]:
    """Parse a binary P6 PPM screendump into (width, height, rgb_bytes)."""
    parts = data.split(b"\n", 3)
    if len(parts) != 4:
        raise AssertionError("Malformed PPM header (fewer than 4 newline-delimited parts)")
    magic, dims, depth, pixels = parts
    width, height = map(int, dims.split())
    expected_len = width * height * 3
    if magic != b"P6" or depth != b"255" or len(pixels) != expected_len:
        raise AssertionError(
            f"Invalid P6 PPM frame: magic={magic!r}, size={width}x{height}, "
            f"depth={depth!r}, bytes={len(pixels)} (expected {expected_len})"
        )
    return width, height, pixels


def save_png(path: Path, width: int, height: int, rgb_bytes: bytes) -> None:
    """Save an RGB24 frame to PNG using Pillow if available, else pure stdlib."""
    try:
        from PIL import Image
        Image.frombytes("RGB", (width, height), rgb_bytes).save(path)
        return
    except ImportError:
        pass

    def png_chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    stride = width * 3
    raw = bytearray((stride + 1) * height)
    dst = 0
    for y in range(height):
        raw[dst] = 0  # Filter type 0 (None)
        dst += 1
        src = y * stride
        raw[dst:dst + stride] = rgb_bytes[src:src + stride]
        dst += stride

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    png_data = (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", idat)
        + png_chunk(b"IEND", b"")
    )
    path.write_bytes(png_data)


def analyze_canvas_frame(
    before_rgb: bytes,
    after_rgb: bytes,
    width: int,
    height: int,
) -> dict:
    """Verify that a live graphical app rendered real, non-blank pixels inside the desktop."""
    y_min = min(32, height // 12)
    y_max = max(y_min + 1, height - max(48, height // 14))
    step = 4

    min_x, min_y = width, height
    max_x, max_y = -1, -1
    changed_samples = 0
    total_samples = 0

    before_mv = memoryview(before_rgb)
    after_mv = memoryview(after_rgb)

    for y in range(y_min, y_max, step):
        row_base = y * width * 3
        for x in range(0, width, step):
            off = row_base + x * 3
            total_samples += 1
            if (
                before_mv[off] != after_mv[off]
                or before_mv[off + 1] != after_mv[off + 1]
                or before_mv[off + 2] != after_mv[off + 2]
            ):
                changed_samples += 1
                if x < min_x:
                    min_x = x
                if x > max_x:
                    max_x = x
                if y < min_y:
                    min_y = y
                if y > max_y:
                    max_y = y

    if changed_samples == 0 or max_x < min_x or max_y < min_y:
        return {
            "ok": False,
            "reason": "no pixels changed in desktop interior after canvas open",
            "changed_samples": 0,
            "changed_ratio": 0.0,
            "bbox": None,
            "distinct_colors": 0,
            "non_black_ratio": 0.0,
            "bright_samples": 0,
            "studio_chrome_hits": 0,
        }

    bw = max_x - min_x + 1
    bh = max_y - min_y + 1

    box_step = 3
    box_samples = 0
    non_black = 0
    bright = 0
    studio_hits = 0
    distinct: set[tuple[int, int, int]] = set()
    for y in range(min_y, min(max_y + 1, height), box_step):
        row_base = y * width * 3
        for x in range(min_x, min(max_x + 1, width), box_step):
            off = row_base + x * 3
            r = after_mv[off]
            g = after_mv[off + 1]
            b = after_mv[off + 2]
            box_samples += 1
            rgb = (r, g, b)
            if len(distinct) < 2048:
                distinct.add(rgb)
            if r + g + b > 18:
                non_black += 1
            if r >= 64 or g >= 64 or b >= 64:
                bright += 1
            if rgb in STUDIO_COLORS:
                studio_hits += 1

    non_black_ratio = non_black / max(1, box_samples)
    reasons = []
    if changed_samples < 350:
        reasons.append(f"too few changed samples ({changed_samples} < 350)")
    if bw < 160 or bh < 90:
        reasons.append(f"changed canvas box too small ({bw}x{bh})")
    if len(distinct) < 6:
        reasons.append(f"too few distinct colors ({len(distinct)} < 6; appears blank/flat)")
    if non_black_ratio < 0.05:
        reasons.append(f"canvas appears mostly black (non_black={non_black_ratio:.3f})")
    if bright < 25:
        reasons.append(f"too few lit UI/artwork pixels (bright={bright} < 25)")

    return {
        "ok": not reasons,
        "reason": "; ".join(reasons) if reasons else "ok",
        "changed_samples": changed_samples,
        "changed_ratio": round(changed_samples / max(1, total_samples), 4),
        "bbox": [min_x, min_y, bw, bh],
        "distinct_colors": len(distinct),
        "non_black_ratio": round(non_black_ratio, 4),
        "bright_samples": bright,
        "studio_chrome_hits": studio_hits,
    }


def extract_cli_stdout(raw_output: str, cmd_sent: str) -> str:
    """Strip shell command echo and ELF64 lifecycle lines to isolate program stdout."""
    lines = []
    for line in raw_output.splitlines():
        s = line.strip()
        if not s:
            continue
        if s == cmd_sent or s.endswith(cmd_sent):
            continue
        if s.startswith("ELF64: "):
            continue
        lines.append(line)
    return "\n".join(lines).strip()


def snippet(text: str, limit: int = 240) -> str:
    flat = " | ".join(line.strip() for line in text.splitlines() if line.strip())
    if len(flat) <= limit:
        return flat
    return "..." + flat[-(limit - 3):]


class AllAppsVM(VM):
    """Extended QEMU VM harness for sweeping all native VibeOS ELF64 binaries."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def __init__(self, *args, accel: str = "kvm", **kwargs):
        self.accel = accel
        super().__init__(*args, **kwargs)

    def text(self, value: str, enter: bool = True) -> None:
        for part in re.split(r"([{}~\n])", value):
            if part == "\n":
                self.key("ret", 0.08, 15)
            elif part in self.EXTRA_SHIFTED:
                self.key("shift-" + self.EXTRA_SHIFTED[part], 0.035, 15)
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", 0.2)

    def shell(self, line: str, expected=None, timeout: float = 15.0) -> str:
        if len(line) >= 127:
            raise ValueError(f"Shell command exceeds INPUT_MAX (127): {len(line)} chars: {line!r}")
        offset = len(self.log())
        self.text(line, enter=True)
        if expected is not None:
            checks = (expected,) if isinstance(expected, str) else tuple(expected)
            for needle in checks:
                self.wait_text(needle, seconds=timeout, start=offset)
        return self.log()[offset:]

    def has_kernel_fault(self) -> str | None:
        log = self.log()
        for marker in KERNEL_FATAL_MARKERS:
            if marker in log:
                return marker
        return None

    def is_alive(self) -> bool:
        return self.process.poll() is None and self.has_kernel_fault() is None

    def ping_shell(self, tag: str, timeout: float = 10.0) -> bool:
        """Verify the guest shell is responsive without raising on timeout."""
        marker = f"aa-ping-{tag}"
        offset = len(self.log())
        try:
            self.text(f"echo {marker}", enter=True)
            deadline = time.monotonic() + timeout
            needle = f"\n{marker}\n"
            while time.monotonic() < deadline:
                if needle in self.log()[offset:]:
                    return True
                if not self.is_alive():
                    return False
                time.sleep(0.05)
        except (OSError, RuntimeError, ValueError):
            return False
        return False

    def wait_elf64_event(self, start: int, timeout: float = 30.0) -> tuple[str, object, str]:
        """Wait for an ELF64 process to exit, fault, cancel, open canvas, or time out."""
        deadline = time.monotonic() + timeout
        exit_re = re.compile(r"ELF64: exit (\d+)\n")
        fault_re = re.compile(r"ELF64: fault (\d+)\n")
        canvas_re = re.compile(r"Canvas:\s*(\d+)x(\d+)\n")
        while time.monotonic() < deadline:
            chunk = self.log()[start:]
            for marker in KERNEL_FATAL_MARKERS:
                if marker in chunk:
                    return "kernel_fault", marker, chunk
            m = fault_re.search(chunk)
            if m:
                return "fault", int(m.group(1)), chunk
            if "ELF64: timed out\n" in chunk:
                return "timed_out", None, chunk
            if "ELF64: cancelled\n" in chunk:
                return "cancelled", None, chunk
            m = exit_re.search(chunk)
            if m:
                return "exit", int(m.group(1)), chunk
            m = canvas_re.search(chunk)
            if m:
                return "canvas", (int(m.group(1)), int(m.group(2))), chunk
            if "Program not found." in chunk:
                return "not_found", None, chunk
            if "Executable read or CRC failed." in chunk:
                return "crc_error", None, chunk
            if "Another program is already running." in chunk:
                return "busy", None, chunk
            if "VibeFS program not found" in chunk:
                return "not_found", None, chunk
            if "Expected a static ELF64" in chunk or "Truncated ELF64 header" in chunk:
                return "bad_elf", None, chunk
            if self.process.poll() is not None:
                return "vm_died", self.process.returncode, chunk
            time.sleep(0.04)
        return "wait_timeout", None, self.log()[start:]

    def wait_elf64_stop(self, start: int, timeout: float = 10.0) -> tuple[str, object, str]:
        """Wait for an already-running ELF64 process to exit, cancel, fault, or time out."""
        deadline = time.monotonic() + timeout
        exit_re = re.compile(r"ELF64: exit (\d+)\n")
        fault_re = re.compile(r"ELF64: fault (\d+)\n")
        while time.monotonic() < deadline:
            chunk = self.log()[start:]
            for marker in KERNEL_FATAL_MARKERS:
                if marker in chunk:
                    return "kernel_fault", marker, chunk
            m = fault_re.search(chunk)
            if m:
                return "fault", int(m.group(1)), chunk
            if "ELF64: timed out\n" in chunk:
                return "timed_out", None, chunk
            if "ELF64: cancelled\n" in chunk:
                return "cancelled", None, chunk
            m = exit_re.search(chunk)
            if m:
                return "exit", int(m.group(1)), chunk
            if self.process.poll() is not None:
                return "vm_died", self.process.returncode, chunk
            time.sleep(0.04)
        return "wait_timeout", None, self.log()[start:]

    def run_cmd(self, command: str, timeout: float = 30.0) -> tuple[str, object, str]:
        start = len(self.log())
        self.shell("run " + command)
        return self.wait_elf64_event(start, timeout=timeout)

    def recover_after_hang(self, tag: str) -> bool:
        """Attempt to cleanly cancel a stuck canvas or background ELF64 task."""
        if not self.is_alive():
            return False
        start = len(self.log())
        try:
            self.key("esc", 0.25)
            kind, _, _ = self.wait_elf64_stop(start, timeout=2.5)
            if kind in ("cancelled", "exit", "fault", "timed_out"):
                return self.ping_shell(f"rec-{tag}", timeout=8.0)
            self.shell("stop")
            self.wait_elf64_stop(start, timeout=5.0)
        except (OSError, RuntimeError, ValueError):
            return False
        return self.ping_shell(f"rec2-{tag}", timeout=8.0)

    def list_home_user(self) -> dict[str, tuple[str, int]]:
        """Return {lowercase_name: (stored_name, size_bytes)} for files in /home/user."""
        marker = "aa-ls-end"
        out = self.shell(f"ls /home/user; echo {marker}", f"\n{marker}\n", timeout=15.0)
        files: dict[str, tuple[str, int]] = {}
        line_re = re.compile(r"^FILE\s+(\S+)\s+(\d+)B\s*$")
        for line in out.splitlines():
            m = line_re.match(line.strip())
            if m:
                name = m.group(1)
                files[name.lower()] = (name, int(m.group(2)))
        return files

    def remove_paths_batched(self, paths: list[str]) -> list[str]:
        """Remove explicit VibeFS paths in INPUT_MAX-safe `rm` batches."""
        marker = "aa-rm-done"
        suffix = f"; echo {marker}"
        removed: list[str] = []
        batches: list[list[str]] = []
        cur: list[str] = []
        for path in paths:
            candidate = "rm " + " ".join(cur + [path]) + suffix
            if cur and len(candidate) >= 122:
                batches.append(cur)
                cur = [path]
            else:
                cur.append(path)
        if cur:
            batches.append(cur)

        for group in batches:
            cmd = "rm " + " ".join(group)
            out = self.shell(cmd + suffix, f"\n{marker}\n", timeout=12.0)
            if "\nOK\n" in out:
                removed.extend(group)
            else:
                # Fall back to one-by-one deletion so a missing file doesn't skip others.
                for single in group:
                    sout = self.shell(f"rm {single}{suffix}", f"\n{marker}\n", timeout=10.0)
                    if "\nOK\n" in sout:
                        removed.append(single)
        return removed

    def capture_frame(
        self,
        name: str,
        save_to_output: bool = False,
    ) -> tuple[int, int, bytes, Path | None, Path | None]:
        """Capture QMP screendump; optionally persist both .ppm and .png into self.output."""
        time.sleep(0.2)
        if save_to_output:
            ppm_path = self.output / f"{name}.ppm"
        else:
            ppm_path = Path(self.tmp.name) / f"{name}.ppm"
        self.command("screendump", {"filename": str(ppm_path)})
        data = ppm_path.read_bytes()
        width, height, pixels = parse_ppm(data)
        png_path: Path | None = None
        if save_to_output:
            png_path = ppm_path.with_suffix(".png")
            save_png(png_path, width, height, pixels)
            if not png_path.is_file() or png_path.stat().st_size == 0:
                raise AssertionError(f"Failed to write PNG screenshot {png_path}")
        return width, height, pixels, (ppm_path if save_to_output else None), png_path


def discover_binaries(vm: AllAppsVM) -> tuple[dict[str, int], bool, list[str], list[str]]:
    """Run `programs` to dynamically discover /bin/* binaries and cross-check curated apps.

    Returns (discovered_map, programs_truncated, missing_curated, extra_discovered).
    """
    log_msg("Discovering installed /bin/* ELF64 binaries via `programs`...")
    out = vm.shell("programs; echo aa-progs-done", "\naa-progs-done\n", timeout=20.0)
    truncated = "Only the first 128 entries are shown." in out

    discovered: dict[str, int] = {}
    prog_re = re.compile(r"^/bin/([A-Za-z0-9._-]+)\s+(\d+)\s+bytes\s*$")
    for line in out.splitlines():
        m = prog_re.match(line.strip())
        if m:
            discovered[m.group(1)] = int(m.group(2))

    # If AppFS holds >128 files (e.g. help books + assets + binaries), `programs` truncates
    # after entry 128. Probe any remaining curated binaries via batched `run file` so no
    # installed binary beyond entry 128 is ever missed!
    not_in_programs = [name for name in ALL_CURATED_APPS if name not in discovered]
    if truncated and not_in_programs and "file" in discovered:
        log_msg(
            f"`programs` hit 128-entry display limit; probing {len(not_in_programs)} "
            f"additional curated /bin/* binaries via `run file`..."
        )
        batches: list[list[str]] = []
        cur: list[str] = []
        for name in not_in_programs:
            tok = f"/bin/{name}"
            if cur and len("run file " + " ".join(cur + [tok])) >= 118:
                batches.append(cur)
                cur = [tok]
            else:
                cur.append(tok)
        if cur:
            batches.append(cur)

        file_re = re.compile(r"^/bin/([A-Za-z0-9._-]+):\s+ELF64 x86-64 executable,\s+(\d+)\s+bytes\s*$")
        for group in batches:
            kind, _, fout = vm.run_cmd("file " + " ".join(group), timeout=25.0)
            if kind in ("kernel_fault", "vm_died"):
                raise RuntimeError(f"Guest failed during `run file` inventory probe: {kind}\n{fout}")
            for line in fout.splitlines():
                m = file_re.match(line.strip())
                if m:
                    discovered[m.group(1)] = int(m.group(2))

    missing_curated = [name for name in ALL_CURATED_APPS if name not in discovered]
    curated_set = set(ALL_CURATED_APPS)
    extra_discovered = sorted(name for name in discovered if name not in curated_set)

    log_msg(
        f"Discovered {len(discovered)} /bin/* binaries "
        f"(studio: {sum(1 for n in STUDIO_APPS if n in discovered)}/{len(STUDIO_APPS)}, "
        f"cli: {sum(1 for n in CLI_APP_NAMES if n in discovered)}/{len(CLI_APP_NAMES)}, "
        f"extra: {len(extra_discovered)})"
    )
    if missing_curated:
        log_msg(
            f"WARNING: {len(missing_curated)} curated binary(ies) not found in /bin/: "
            + ", ".join(missing_curated)
        )
    if extra_discovered:
        log_msg("Extra dynamically discovered /bin/* binaries: " + ", ".join(extra_discovered))

    return discovered, truncated, missing_curated, extra_discovered


def cleanup_home_test_files(
    vm: AllAppsVM,
    baseline_home: dict[str, tuple[str, int]],
    cleanup_stats: dict,
    reason: str = "periodic",
) -> int:
    """Clean up /home/user/*-test.* and any scratch files created since baseline."""
    if not vm.is_alive():
        return 0
    current = vm.list_home_user()
    to_remove: list[str] = []
    for key, (stored_name, _size) in sorted(current.items()):
        is_test_artifact = "-test." in key or key.endswith("-test")
        is_new_scratch = key not in baseline_home
        if is_test_artifact or is_new_scratch:
            to_remove.append(f"/home/user/{stored_name}")

    if not to_remove:
        return 0

    removed = vm.remove_paths_batched(to_remove)
    cleanup_stats["cycles"] += 1
    cleanup_stats["files_removed"] += len(removed)
    cleanup_stats["removed_files"].extend(removed)
    log_msg(
        f"CLEANUP ({reason}): removed {len(removed)}/{len(to_remove)} file(s) from /home/user "
        f"(remaining in /home/user: {len(current) - len(removed)})"
    )
    return len(removed)


def test_studio_app(vm: AllAppsVM, app: str, timeout: float) -> AppResult:
    """Run `run <app> --self-test` and strictly assert `<app>: OK`, exit 0, zero faults."""
    cmd = f"{app} --self-test"
    t0 = time.monotonic()
    kind, detail, chunk = vm.run_cmd(cmd, timeout=timeout)
    elapsed = round(time.monotonic() - t0, 2)
    stdout = extract_cli_stdout(chunk, "run " + cmd)
    tail = snippet(stdout or chunk)

    if kind == "kernel_fault":
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, kind, None,
                         f"KERNEL FAULT ({detail})", tail)
    if kind == "vm_died":
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, kind, None,
                         f"QEMU exited unexpectedly (rc={detail})", tail)
    if kind == "fault":
        vm.ping_shell(f"post-fault-{app}", timeout=8.0)
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, f"fault {detail}", None,
                         f"ELF64: fault {detail}", tail)
    if kind == "timed_out":
        vm.ping_shell(f"post-to-{app}", timeout=8.0)
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, "timed_out", None,
                         "ELF64: timed out", tail)
    if kind == "canvas":
        vm.recover_after_hang(f"canvas-{app}")
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, f"canvas {detail}", None,
                         "opened GUI canvas instead of running --self-test", tail)
    if kind == "wait_timeout":
        vm.recover_after_hang(f"to-{app}")
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, "wait_timeout", None,
                         f"timed out waiting >{timeout:.0f}s for exit", tail)
    if kind != "exit":
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, kind, None,
                         f"unexpected event {kind} ({detail})", tail)

    code = int(detail) if isinstance(detail, int) else -1
    if "KERNEL FAULT" in chunk or "ELF64: fault" in chunk or "ELF64: timed out" in chunk:
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, f"exit {code}", code,
                         "fault/timeout marker present in output", tail)
    if code != 0:
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, f"exit {code}", code,
                         f"non-zero exit code {code}", tail)

    expected_ok = f"{app}: OK"
    if expected_ok not in stdout:
        return AppResult(app, "studio", "run " + cmd, "FAIL", elapsed, "exit 0", 0,
                         f"missing expected {expected_ok!r} in stdout", tail)

    return AppResult(app, "studio", "run " + cmd, "PASS", elapsed, "exit 0", 0, expected_ok, tail)


def test_cli_app(
    vm: AllAppsVM,
    spec: CliTestSpec,
    timeout: float,
    expected_faults_ref: list[int],
) -> AppResult:
    """Execute a real functional verification check for a CLI/system/compiler ELF64 binary."""
    t0 = time.monotonic()

    if spec.mode == "fault14":
        kind, detail, chunk = vm.run_cmd(spec.command, timeout=timeout)
        elapsed = round(time.monotonic() - t0, 2)
        tail = snippet(chunk)
        if kind == "kernel_fault" or kind == "vm_died":
            return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, kind, None,
                             f"fatal guest crash during fault test ({detail})", tail)
        if kind != "fault" or detail != 14:
            return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed,
                             f"{kind} {detail}", None,
                             f"expected Ring-3 fault 14, got {kind} {detail}", tail)
        expected_faults_ref[0] += 1
        if not vm.ping_shell("post-fault-cli", timeout=8.0):
            return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, "fault 14",
                             None, "shell unresponsive after expected Ring-3 fault 14", tail)
        return AppResult(spec.name, "cli", "run " + spec.command, "PASS", elapsed, "fault 14",
                         None, "Ring-3 fault 14 isolated cleanly", tail)

    if spec.mode == "spin_cancel":
        start = len(vm.log())
        try:
            vm.shell("run spin", "ELF64: started /bin/spin", timeout=10.0)
            vm.shell("stop", "ELF64: cancelled", timeout=10.0)
        except AssertionError as exc:
            elapsed = round(time.monotonic() - t0, 2)
            vm.recover_after_hang("spin")
            return AppResult(spec.name, "cli", "run spin; stop", "FAIL", elapsed, "error", None,
                             snippet(str(exc), 180), snippet(vm.log()[start:]))
        elapsed = round(time.monotonic() - t0, 2)
        chunk = vm.log()[start:]
        if "KERNEL FAULT" in chunk or "ELF64: fault" in chunk:
            return AppResult(spec.name, "cli", "run spin; stop", "FAIL", elapsed, "fault", None,
                             "unexpected fault during spin/stop", snippet(chunk))
        return AppResult(spec.name, "cli", "run spin; stop", "PASS", elapsed, "cancelled", None,
                         "preempted & cancelled cleanly", snippet(chunk))

    if spec.mode == "cc_compile":
        src = "/home/user/aa-cc-test.c"
        out_bin = "/home/user/aa-cc-test"
        try:
            vm.shell(f"write {src} 'int main(void){{return 0;}}'", "OK", timeout=10.0)
        except AssertionError as exc:
            elapsed = round(time.monotonic() - t0, 2)
            return AppResult(spec.name, "cli", f"run cc {src} {out_bin}", "FAIL", elapsed,
                             "write_err", None, snippet(str(exc), 180), "")
        kind, detail, chunk = vm.run_cmd(f"cc {src} {out_bin}", timeout=timeout)
        if kind != "exit" or detail != 0 or f"cc: wrote {out_bin}" not in chunk:
            elapsed = round(time.monotonic() - t0, 2)
            vm.remove_paths_batched([src, out_bin])
            return AppResult(spec.name, "cli", f"run cc {src} {out_bin}", "FAIL", elapsed,
                             f"{kind} {detail}", detail if isinstance(detail, int) else None,
                             f"cc compile failed ({kind} {detail})", snippet(chunk))
        rkind, rdetail, rchunk = vm.run_cmd(out_bin, timeout=timeout)
        vm.remove_paths_batched([src, out_bin])
        elapsed = round(time.monotonic() - t0, 2)
        if rkind != "exit" or rdetail != 0:
            return AppResult(spec.name, "cli", f"run cc {src} {out_bin}", "FAIL", elapsed,
                             f"{rkind} {rdetail}", rdetail if isinstance(rdetail, int) else None,
                             f"compiled binary failed ({rkind} {rdetail})", snippet(rchunk))
        return AppResult(spec.name, "cli", f"run cc {src} {out_bin}", "PASS", elapsed, "exit 0", 0,
                         "compiled & ran ELF64 exit 0", snippet(chunk))

    # Normal CLI command check
    kind, detail, chunk = vm.run_cmd(spec.command, timeout=timeout)
    elapsed = round(time.monotonic() - t0, 2)
    stdout = extract_cli_stdout(chunk, "run " + spec.command)
    tail = snippet(stdout or chunk)

    if kind == "kernel_fault":
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, kind, None,
                         f"KERNEL FAULT ({detail})", tail)
    if kind == "vm_died":
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, kind, None,
                         f"QEMU exited unexpectedly (rc={detail})", tail)
    if kind in ("fault", "timed_out"):
        vm.ping_shell(f"post-{spec.name}", timeout=8.0)
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed,
                         f"{kind} {detail}" if detail is not None else kind, None,
                         f"ELF64: {kind}" + (f" {detail}" if detail is not None else ""), tail)
    if kind == "canvas":
        vm.recover_after_hang(f"cli-canvas-{spec.name}")
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, "canvas", None,
                         "unexpectedly opened GUI canvas", tail)
    if kind == "wait_timeout":
        vm.recover_after_hang(f"cli-to-{spec.name}")
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, "wait_timeout",
                         None, f"timed out waiting >{timeout:.0f}s", tail)
    if kind != "exit":
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, kind, None,
                         f"unexpected event {kind} ({detail})", tail)

    code = int(detail) if isinstance(detail, int) else -1
    if code != spec.expect_exit:
        return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed, f"exit {code}",
                         code, f"expected exit {spec.expect_exit}, got {code}", tail)
    for needle in spec.expect_substrings:
        if needle.lower() not in stdout.lower():
            return AppResult(spec.name, "cli", "run " + spec.command, "FAIL", elapsed,
                             f"exit {code}", code, f"missing expected {needle!r}", tail)

    detail_note = spec.expect_substrings[0] if spec.expect_substrings else "exit 0 OK"
    return AppResult(spec.name, "cli", "run " + spec.command, "PASS", elapsed, f"exit {code}", code,
                     detail_note, tail)


def test_extra_discovered_app(vm: AllAppsVM, app: str, timeout: float) -> AppResult:
    """Dynamically test any extra /bin/* binary not in the curated catalog."""
    t0 = time.monotonic()
    cmd = f"{app} --self-test"
    kind, detail, chunk = vm.run_cmd(cmd, timeout=timeout)
    stdout = extract_cli_stdout(chunk, "run " + cmd)
    tail = snippet(stdout or chunk)

    if kind in ("kernel_fault", "vm_died", "fault", "timed_out", "wait_timeout"):
        elapsed = round(time.monotonic() - t0, 2)
        if kind in ("fault", "timed_out", "wait_timeout"):
            vm.recover_after_hang(f"extra-{app}")
        return AppResult(app, "extra", "run " + cmd, "FAIL", elapsed,
                         f"{kind} {detail}" if detail is not None else kind, None,
                         f"failed with {kind} ({detail})", tail)

    if kind == "exit" and detail == 0:
        elapsed = round(time.monotonic() - t0, 2)
        if re.search(r"\bFAIL\b", stdout):
            return AppResult(app, "extra", "run " + cmd, "FAIL", elapsed, "exit 0", 0,
                             "reported FAIL in --self-test output", tail)
        ok_tag = f"{app}: OK" if f"{app}: OK" in stdout else "self-test exit 0"
        return AppResult(app, "extra", "run " + cmd, "PASS", elapsed, "exit 0", 0, ok_tag, tail)

    if kind == "canvas":
        vm.recover_after_hang(f"extra-canvas-{app}")

    # Fallback: probe --help if --self-test was unsupported or opened a canvas.
    hcmd = f"{app} --help"
    hkind, hdetail, hchunk = vm.run_cmd(hcmd, timeout=timeout)
    elapsed = round(time.monotonic() - t0, 2)
    hstdout = extract_cli_stdout(hchunk, "run " + hcmd)
    htail = snippet(hstdout or hchunk)
    if hkind == "exit" and hdetail == 0 and hstdout:
        return AppResult(app, "extra", "run " + hcmd, "PASS", elapsed, "exit 0", 0,
                         "--help exit 0", htail)
    if hkind == "canvas":
        vm.recover_after_hang(f"extra-help-canvas-{app}")
        return AppResult(app, "extra", "run " + hcmd, "FAIL", elapsed, "canvas", None,
                         "opened canvas on both --self-test and --help", htail)
    return AppResult(app, "extra", "run " + hcmd, "FAIL", elapsed,
                     f"{hkind} {hdetail}", hdetail if isinstance(hdetail, int) else None,
                     f"both --self-test ({kind} {detail}) and --help ({hkind} {hdetail}) failed",
                     htail)


def test_live_gui_app(vm: AllAppsVM, app: str, timeout: float) -> GuiResult:
    """Launch a graphical studio app, capture PPM+PNG, check pixels, and exit cleanly via Esc."""
    t0 = time.monotonic()
    if not vm.ping_shell(f"gui-pre-{app}", timeout=10.0):
        return GuiResult(app, "FAIL", round(time.monotonic() - t0, 2),
                         reason="shell unresponsive before live GUI launch")

    bw, bh, before_rgb, _, _ = vm.capture_frame(f"pre-gui-{app}", save_to_output=False)

    start = len(vm.log())
    vm.shell(f"run {app}")
    kind, detail, chunk = vm.wait_elf64_event(start, timeout=timeout)
    if kind != "canvas":
        elapsed = round(time.monotonic() - t0, 2)
        if kind in ("wait_timeout", "fault", "timed_out"):
            vm.recover_after_hang(f"gui-launch-{app}")
        return GuiResult(
            app, "FAIL", elapsed,
            reason=f"did not open canvas (got {kind} {detail}): {snippet(chunk, 140)}",
        )

    canvas_w, canvas_h = detail  # type: ignore[misc]
    canvas_str = f"{canvas_w}x{canvas_h}"

    settle = 0.50 if vm.accel == "kvm" else 1.10
    time.sleep(settle)
    shot_base = f"gui-{app}"
    aw, ah, after_rgb, ppm_path, png_path = vm.capture_frame(shot_base, save_to_output=True)
    if (aw, ah) != (bw, bh):
        vm.recover_after_hang(f"gui-res-{app}")
        return GuiResult(
            app, "FAIL", round(time.monotonic() - t0, 2), canvas=canvas_str,
            reason=f"resolution changed unexpectedly {bw}x{bh} -> {aw}x{ah}",
            ppm=str(ppm_path) if ppm_path else None,
            png=str(png_path) if png_path else None,
        )

    metrics = analyze_canvas_frame(before_rgb, after_rgb, aw, ah)
    if not metrics["ok"]:
        # Give heavy software 3D/raytracer/fractal renderers a second beat before failing.
        time.sleep(0.85 if vm.accel == "kvm" else 1.75)
        aw, ah, after_rgb, ppm_path, png_path = vm.capture_frame(shot_base, save_to_output=True)
        metrics = analyze_canvas_frame(before_rgb, after_rgb, aw, ah)

    # Always exit cleanly with Esc regardless of pixel metric pass/fail.
    esc_start = len(vm.log())
    vm.key("esc", 0.25)
    ekind, edetail, echunk = vm.wait_elf64_stop(esc_start, timeout=10.0)
    if ekind == "wait_timeout":
        # Send a second Esc in case app intercepted one before canvas stop drained.
        vm.key("esc", 0.25)
        ekind, edetail, echunk = vm.wait_elf64_stop(esc_start, timeout=6.0)

    elapsed = round(time.monotonic() - t0, 2)
    ppm_str = str(ppm_path) if ppm_path else None
    png_str = str(png_path) if png_path else None

    if ekind not in ("cancelled", "exit") or (ekind == "exit" and edetail != 0):
        vm.recover_after_hang(f"gui-esc-{app}")
        return GuiResult(
            app, "FAIL", elapsed, canvas=canvas_str, exit_status=f"{ekind} {edetail}",
            reason=f"failed to exit cleanly on Esc ({ekind} {edetail}): {snippet(echunk, 120)}",
            metrics=metrics, ppm=ppm_str, png=png_str,
        )

    exit_label = "esc (cancelled)" if ekind == "cancelled" else "esc (exit 0)"

    if not metrics["ok"]:
        vm.ping_shell(f"gui-post-fail-{app}", timeout=8.0)
        return GuiResult(
            app, "FAIL", elapsed, canvas=canvas_str, exit_status=exit_label,
            reason=f"non-blank canvas check failed: {metrics['reason']}",
            metrics=metrics, ppm=ppm_str, png=png_str,
        )

    if not vm.ping_shell(f"gui-post-{app}", timeout=10.0):
        return GuiResult(
            app, "FAIL", elapsed, canvas=canvas_str, exit_status=exit_label,
            reason="shell unresponsive after Esc exit",
            metrics=metrics, ppm=ppm_str, png=png_str,
        )

    return GuiResult(
        app, "PASS", elapsed, canvas=canvas_str, exit_status=exit_label,
        reason=f"{metrics['distinct_colors']} colors, bbox={metrics['bbox']}",
        metrics=metrics, ppm=ppm_str, png=png_str,
    )


def build_test_queue(
    discovered: dict[str, int],
    extra_discovered: list[str],
    studio_only: bool,
    filter_spec: str | None,
    batch: tuple[int, int] | None,
) -> list[tuple[str, str]]:
    """Build deterministic ordered list of (app_name, kind) to test."""
    ordered: list[tuple[str, str]] = []
    for name in STUDIO_APPS:
        if name in discovered:
            ordered.append((name, "studio"))
    if not studio_only:
        for name in CLI_APP_NAMES:
            if name in discovered:
                ordered.append((name, "cli"))
    for name in extra_discovered:
        ordered.append((name, "extra"))

    if filter_spec:
        prefixes = tuple(p.strip().lower() for p in filter_spec.split(",") if p.strip())
        ordered = [
            (name, kind)
            for (name, kind) in ordered
            if any(name.lower().startswith(pref) for pref in prefixes)
        ]

    if batch is not None:
        ordered = apply_batch_slice(ordered, batch)

    return ordered


def select_gui_sample_apps(
    discovered: dict[str, int],
    queue: list[tuple[str, str]],
    explicit_gui_apps: str | None,
    filter_spec: str | None,
    batch: tuple[int, int] | None,
) -> list[str]:
    """Select the live graphical apps to test when --gui-sample / --gui-apps is enabled."""
    if explicit_gui_apps:
        requested = [a.strip() for a in explicit_gui_apps.split(",") if a.strip()]
        missing = [a for a in requested if a not in discovered]
        if missing:
            raise RuntimeError(f"--gui-apps requested binary(ies) not installed in /bin/: {missing}")
        return requested

    queued_studio = [name for name, kind in queue if kind == "studio"]
    queued_studio_set = set(queued_studio)

    # Prefer canonical representatives that are in the current active queue.
    chosen = [name for name in DEFAULT_GUI_SAMPLE_APPS if name in queued_studio_set]
    if chosen:
        return chosen

    # If --filter or --batch selected studio apps outside DEFAULT_GUI_SAMPLE_APPS, sample from them.
    if queued_studio:
        cap = 6 if filter_spec else (3 if batch else len(DEFAULT_GUI_SAMPLE_APPS))
        return queued_studio[:cap]

    # Fallback: if only CLI apps were in queue (unlikely with --gui-sample), use installed defaults.
    return [name for name in DEFAULT_GUI_SAMPLE_APPS if name in discovered][:6]


def print_summary_table(
    results: list[AppResult],
    gui_results: list[GuiResult],
    missing_curated: list[str],
    global_audit: dict,
    elapsed_s: float,
    accel: str,
    result_json_path: Path,
) -> None:
    bar = "=" * 92
    sub = "-" * 92
    print()
    print(bar)
    print("VibeOS All-Apps End-to-End Verification Summary")
    print(bar)
    print(f"{'APP':<18} {'KIND':<7} {'STATUS':<7} {'TIME':>6}  {'EVENT':<14} DETAILS")
    print(sub)
    for r in results:
        detail = r.reason or r.stdout_tail
        if len(detail) > 40:
            detail = detail[:37] + "..."
        print(
            f"{r.name:<18} {r.kind:<7} {r.status:<7} {r.elapsed_s:>5.2f}s  "
            f"{r.event:<14} {detail}"
        )

    if gui_results:
        print(bar)
        print("Live GUI Sample Verification (--gui-sample)")
        print(sub)
        print(f"{'APP':<18} {'STATUS':<7} {'TIME':>6}  {'CANVAS':<10} {'EXIT':<16} DETAILS")
        print(sub)
        for g in gui_results:
            detail = g.reason
            if len(detail) > 34:
                detail = detail[:31] + "..."
            print(
                f"{g.name:<18} {g.status:<7} {g.elapsed_s:>5.2f}s  "
                f"{g.canvas or '-':<10} {g.exit_status or '-':<16} {detail}"
            )

    print(bar)
    if missing_curated:
        print(f"WARN (missing {len(missing_curated)} curated /bin/*): {', '.join(missing_curated)}")

    passed = sum(1 for r in results if r.status == "PASS")
    failed = sum(1 for r in results if r.status == "FAIL")
    aborted = sum(1 for r in results if r.status == "ABORTED")
    gui_pass = sum(1 for g in gui_results if g.status == "PASS")
    gui_fail = sum(1 for g in gui_results if g.status != "PASS")

    summary_line = (
        f"APPS: {len(results)} tested | {passed} PASS | {failed} FAIL | {aborted} ABORTED"
    )
    if gui_results:
        summary_line += f"  ||  GUI: {len(gui_results)} tested | {gui_pass} PASS | {gui_fail} FAIL"
    summary_line += (
        f"  ||  AUDIT: kfault={global_audit['kernel_faults']} "
        f"efault={global_audit['elf64_faults']}/{global_audit['expected_elf64_faults']} "
        f"timeout={global_audit['elf64_timeouts']}"
    )
    summary_line += f"  ({accel}, {elapsed_s:.1f}s)"
    print(summary_line)
    print(f"Result JSON: {result_json_path}")

    failures = [r for r in results if r.status != "PASS"]
    gui_failures = [g for g in gui_results if g.status != "PASS"]
    if failures or gui_failures:
        print(sub)
        print("FAILURES:")
        for r in failures:
            print(f"  - {r.name} [{r.kind}] ({r.status}): {r.reason}")
            if r.stdout_tail:
                print(f"      output: {r.stdout_tail}")
        for g in gui_failures:
            print(f"  - {g.name} [gui] ({g.status}): {g.reason}")
    print(bar, flush=True)


def run_suite(args: argparse.Namespace) -> int:
    image_arg = (
        args.image_positional
        if (args.image_positional and args.image == DEFAULT_IMAGE)
        else args.image
    )
    image_path = Path(image_arg).resolve()
    if not image_path.is_file():
        print(f"ERROR: disk image not found: {image_path}", file=sys.stderr)
        return 2

    orig_stat = image_path.stat()
    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    result_json_path = output_dir / "result.json"

    batch_tag = f"b{args.batch[0]}of{args.batch[1]}" if args.batch else "full"
    vm_name = f"all-apps-{batch_tag}"

    extra_args = [
        "-accel", args.accel,
        "-nic", "none",
        *HDA_AUDIO_ARGS,
    ]
    guest_opts = dict(
        memory=args.memory,
        qemu="qemu-system-x86_64",
        cpu="host" if args.accel == "kvm" else "max",
        extra_args=extra_args,
        accel=args.accel,
    )

    started = time.monotonic()
    discovered: dict[str, int] = {}
    programs_truncated = False
    missing_curated: list[str] = []
    extra_discovered: list[str] = []
    boot_info: dict[str, object] = {}
    results: list[AppResult] = []
    gui_results: list[GuiResult] = []
    cleanup_stats: dict[str, object] = {
        "cycles": 0,
        "files_removed": 0,
        "removed_files": [],
    }
    expected_faults_ref = [0]
    fatal_error: str | None = None
    serial_log_text = ""

    # Always run against a private disposable copy; NEVER touch source --image!
    with tempfile.TemporaryDirectory(prefix="vibe-all-apps-") as work:
        disk = Path(work) / "vibeos.img"
        shutil.copyfile(image_path, disk)

        log_msg(
            f"Booting disposable copy of {image_path.name} "
            f"(accel={args.accel}, mem={args.memory}MiB, HDA audio enabled)"
        )
        try:
            with AllAppsVM(
                disk,
                output_dir,
                name=vm_name,
                snapshot=False,
                **guest_opts,
            ) as vm:
                boot_log = vm.log()
                boot_info = {
                    "appfs_mounted": "AppFS mounted" in boot_log,
                    "elf64_ready": "ELF64: ready" in boot_log,
                    "hda_logged": ("HDA" in boot_log or "Audio" in boot_log),
                    "graphics_ready": "Graphics " in boot_log,
                }
                if not boot_info["appfs_mounted"]:
                    raise RuntimeError("AppFS did not mount during boot")
                if not boot_info["elf64_ready"]:
                    raise RuntimeError("ELF64 runtime is not ready")

                discovered, programs_truncated, missing_curated, extra_discovered = (
                    discover_binaries(vm)
                )
                boot_info["programs_truncated"] = programs_truncated

                queue = build_test_queue(
                    discovered=discovered,
                    extra_discovered=extra_discovered,
                    studio_only=args.studio_only,
                    filter_spec=args.filter,
                    batch=args.batch,
                )
                if not queue:
                    raise RuntimeError(
                        f"No installed /bin/* binaries matched filter={args.filter!r}, "
                        f"batch={args.batch!r}, studio_only={args.studio_only}"
                    )

                baseline_home = vm.list_home_user()
                # Remove any stale *-test.* files already present in /home/user before
                # sweeping so create-only vibe_save_file calls never collide with leftovers.
                stale_tests = [
                    f"/home/user/{stored_name}"
                    for key, (stored_name, _sz) in sorted(baseline_home.items())
                    if "-test." in key or key.endswith("-test")
                ]
                if stale_tests:
                    removed_stale = vm.remove_paths_batched(stale_tests)
                    cleanup_stats["cycles"] += 1
                    cleanup_stats["files_removed"] += len(removed_stale)
                    cleanup_stats["removed_files"].extend(removed_stale)
                    baseline_home = vm.list_home_user()
                    log_msg(f"Pre-sweep cleanup removed {len(removed_stale)} stale *-test* file(s)")
                log_msg(
                    f"Starting sweep of {len(queue)} binary(ies) "
                    f"(baseline /home/user files: {len(baseline_home)}, "
                    f"cleanup every {args.cleanup_every} apps)"
                )

                since_cleanup = 0
                aborted_reason: str | None = None

                for idx, (app_name, kind) in enumerate(queue, start=1):
                    if aborted_reason is not None:
                        results.append(
                            AppResult(app_name, kind, f"run {app_name}", "ABORTED",
                                      reason=aborted_reason)
                        )
                        continue

                    if kind == "studio":
                        res = test_studio_app(vm, app_name, args.timeout)
                    elif kind == "cli":
                        res = test_cli_app(vm, CLI_BY_NAME[app_name], args.timeout,
                                           expected_faults_ref)
                    else:
                        res = test_extra_discovered_app(vm, app_name, args.timeout)

                    results.append(res)
                    log_msg(
                        f"{idx:>2}/{len(queue)} {res.status:<4}  {res.name:<16} "
                        f"[{res.kind:<6}] ({res.elapsed_s:>5.2f}s)  {res.event:<12} {res.reason}"
                    )

                    since_cleanup += 1

                    # Abort remaining apps if kernel panicked or QEMU died.
                    kfault = vm.has_kernel_fault()
                    if kfault or vm.process.poll() is not None:
                        aborted_reason = f"guest fatal failure after {app_name}: {kfault or 'VM exited'}"
                        log_msg(f"FATAL: {aborted_reason}")
                        continue

                    if args.fail_fast and res.status != "PASS":
                        aborted_reason = f"--fail-fast triggered by {app_name}"
                        continue

                    # Periodically clean up /home/user/*-test.* so VibeFS FS_MAX_NODES=64
                    # is never exhausted during the 54+ app sweep!
                    if since_cleanup >= args.cleanup_every:
                        cleanup_home_test_files(vm, baseline_home, cleanup_stats,
                                                reason=f"after {idx} apps")
                        since_cleanup = 0

                # Final cleanup after the main sweep.
                if vm.is_alive() and since_cleanup > 0:
                    cleanup_home_test_files(vm, baseline_home, cleanup_stats, reason="post-sweep")

                # Optional live GUI sample verification.
                do_gui = args.gui_sample or bool(args.gui_apps)
                if do_gui and aborted_reason is None and vm.is_alive():
                    gui_apps = select_gui_sample_apps(
                        discovered=discovered,
                        queue=queue,
                        explicit_gui_apps=args.gui_apps,
                        filter_spec=args.filter,
                        batch=args.batch,
                    )
                    log_msg(
                        f"Starting live GUI sample verification ({len(gui_apps)} apps; "
                        f"screenshots -> {output_dir})"
                    )
                    for gidx, gapp in enumerate(gui_apps, start=1):
                        if not vm.is_alive():
                            gui_results.append(
                                GuiResult(gapp, "ABORTED", reason="VM no longer alive")
                            )
                            continue
                        gres = test_live_gui_app(vm, gapp, args.timeout)
                        gui_results.append(gres)
                        log_msg(
                            f"GUI {gidx:>2}/{len(gui_apps)} {gres.status:<4}  {gres.name:<16} "
                            f"({gres.elapsed_s:>5.2f}s)  canvas={gres.canvas or '-':<8} "
                            f"{gres.exit_status or '-'}  {gres.reason}"
                        )
                        if args.fail_fast and gres.status != "PASS":
                            break

                serial_log_text = vm.log()
        except Exception as exc:
            fatal_error = f"{type(exc).__name__}: {exc}"
            log_msg(f"ERROR: {fatal_error}")
            serial_path = output_dir / f"{vm_name}-serial.log"
            if serial_path.is_file():
                serial_log_text = serial_path.read_text(errors="replace")

    # Sanity invariant: original source disk image was NEVER modified.
    post_stat = image_path.stat()
    if post_stat.st_size != orig_stat.st_size or post_stat.st_mtime_ns != orig_stat.st_mtime_ns:
        fatal_error = (fatal_error + "; " if fatal_error else "") + (
            f"Source disk image {image_path} was modified unexpectedly!"
        )

    elapsed_s = round(time.monotonic() - started, 2)

    # Global serial log audit across the entire run.
    kfault_count = serial_log_text.count("KERNEL FAULT")
    tfault_count = serial_log_text.count("Triple fault")
    efault_count = len(re.findall(r"ELF64: fault \d+\n", serial_log_text))
    etimeout_count = serial_log_text.count("ELF64: timed out\n")
    audit_ok = (
        kfault_count == 0
        and tfault_count == 0
        and etimeout_count == 0
        and efault_count == expected_faults_ref[0]
    )
    global_audit = {
        "kernel_faults": kfault_count,
        "triple_faults": tfault_count,
        "elf64_faults": efault_count,
        "expected_elf64_faults": expected_faults_ref[0],
        "elf64_timeouts": etimeout_count,
        "ok": audit_ok,
    }

    app_passed = sum(1 for r in results if r.status == "PASS")
    app_failed = sum(1 for r in results if r.status == "FAIL")
    app_aborted = sum(1 for r in results if r.status == "ABORTED")
    gui_passed = sum(1 for g in gui_results if g.status == "PASS")
    gui_failed = sum(1 for g in gui_results if g.status != "PASS")

    strict_missing_fail = bool(args.strict_inventory and missing_curated)
    overall_pass = (
        fatal_error is None
        and len(results) > 0
        and app_failed == 0
        and app_aborted == 0
        and gui_failed == 0
        and audit_ok
        and not strict_missing_fail
    )

    payload = {
        "status": "PASS" if overall_pass else "FAIL",
        "fatal_error": fatal_error,
        "image": str(image_path),
        "output": str(output_dir),
        "accel": args.accel,
        "memory_mib": args.memory,
        "timeout_s": args.timeout,
        "batch": f"{args.batch[0]}/{args.batch[1]}" if args.batch else None,
        "filter": args.filter,
        "studio_only": args.studio_only,
        "gui_sample": bool(args.gui_sample or args.gui_apps),
        "cleanup_every": args.cleanup_every,
        "strict_inventory": args.strict_inventory,
        "hda_audio_args": list(HDA_AUDIO_ARGS),
        "elapsed_seconds": elapsed_s,
        "boot_info": boot_info,
        "discovered_count": len(discovered),
        "discovered_binaries": discovered,
        "missing_curated_binaries": missing_curated,
        "extra_discovered_binaries": extra_discovered,
        "cleanup_stats": cleanup_stats,
        "counts": {
            "tested": len(results),
            "passed": app_passed,
            "failed": app_failed,
            "aborted": app_aborted,
            "gui_tested": len(gui_results),
            "gui_passed": gui_passed,
            "gui_failed": gui_failed,
        },
        "global_audit": global_audit,
        "results": [
            {
                "name": r.name,
                "kind": r.kind,
                "command": r.command,
                "status": r.status,
                "elapsed_s": r.elapsed_s,
                "event": r.event,
                "exit_code": r.exit_code,
                "reason": r.reason,
                "stdout_tail": r.stdout_tail,
            }
            for r in results
        ],
        "gui_results": [
            {
                "name": g.name,
                "status": g.status,
                "elapsed_s": g.elapsed_s,
                "canvas": g.canvas,
                "exit_status": g.exit_status,
                "reason": g.reason,
                "metrics": g.metrics,
                "ppm": g.ppm,
                "png": g.png,
            }
            for g in gui_results
        ],
    }
    result_json_path.write_text(json.dumps(payload, indent=2) + "\n")

    print_summary_table(
        results=results,
        gui_results=gui_results,
        missing_curated=missing_curated,
        global_audit=global_audit,
        elapsed_s=elapsed_s,
        accel=args.accel,
        result_json_path=result_json_path,
    )
    if fatal_error:
        print(f"FATAL ERROR: {fatal_error}", file=sys.stderr)
    if strict_missing_fail:
        print(
            f"STRICT INVENTORY FAILURE: missing {len(missing_curated)} curated binary(ies): "
            + ", ".join(missing_curated),
            file=sys.stderr,
        )

    return 0 if overall_pass else 1


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--image",
        default=DEFAULT_IMAGE,
        help=f"path to VibeOS disk image (default: {DEFAULT_IMAGE}; never modified)",
    )
    parser.add_argument(
        "image_positional",
        nargs="?",
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--output",
        default=DEFAULT_OUTPUT,
        help=f"directory for result.json, serial logs, and --gui-sample screenshots (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "--batch",
        type=parse_batch_spec,
        default=None,
        metavar="N/M",
        help="run 1-indexed batch N out of M balanced slices (e.g. --batch 1/4)",
    )
    parser.add_argument(
        "--filter",
        default=None,
        metavar="PREFIX",
        help="only test binaries matching prefix (comma-separated prefixes allowed, e.g. --filter vibe or --filter art,cad)",
    )
    parser.add_argument(
        "--studio-only",
        action="store_true",
        help="only test graphical ArtCraft & Vibe studio apps (skip CLI utilities)",
    )
    parser.add_argument(
        "--gui-sample",
        action="store_true",
        help="also launch a representative set of studio apps live, save PNG/PPM screenshots into --output, verify non-blank pixels, and exit via Esc",
    )
    parser.add_argument(
        "--gui-apps",
        default=None,
        metavar="APP1,APP2",
        help="explicit comma-separated list of apps for live GUI verification (implies --gui-sample)",
    )
    parser.add_argument(
        "--cleanup-every",
        type=int,
        default=DEFAULT_CLEANUP_EVERY,
        metavar="N",
        help=f"clean up /home/user/*-test.* every N apps to stay well below VibeFS FS_MAX_NODES=64 (default: {DEFAULT_CLEANUP_EVERY})",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU accelerator (default: kvm if /dev/kvm is accessible, else tcg)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=DEFAULT_MEMORY_MIB,
        help=f"guest RAM in MiB (default: {DEFAULT_MEMORY_MIB})",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_TIMEOUT_S,
        help=f"per-app timeout in seconds (default: {DEFAULT_TIMEOUT_S})",
    )
    parser.add_argument(
        "--strict-inventory",
        action="store_true",
        help="fail (exit non-zero) if any curated binary is missing from /bin/",
    )
    parser.add_argument(
        "--fail-fast",
        action="store_true",
        help="abort the sweep immediately on the first failed app",
    )
    return parser


def main() -> None:
    parser = build_parser()
    args = parser.parse_args()
    if args.cleanup_every < 1:
        parser.error("--cleanup-every must be >= 1")
    if args.memory < 256:
        parser.error("--memory must be >= 256 MiB for x86-64 ELF64 execution")
    if args.timeout <= 0:
        parser.error("--timeout must be > 0")
    sys.exit(run_suite(args))


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
