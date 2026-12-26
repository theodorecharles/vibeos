#!/usr/bin/env python3
"""Automated QEMU x86-64 verification suite for the ArtCraft Creative Suite.

Exercises all 20 native ELF64 ArtCraft Creative Suite binaries installed in
VibeOS AppFS (/bin/*) on a disposable copy of the supplied disk image:

  1. Binary inventory & ELF64 verification across all 20 /bin/* executables.
  2. CLI --help and --self-test / batch capability checks where supported.
  3. Live graphical launch, 640x360 canvas non-blank render verification,
     optional live PNG/PPM screenshot capture, and clean q / Esc exit without
     kernel panic, fault, or hang.
  4. Real file export verification in VibeFS (/home/user/) with binary header
     and structural validation (BMP, WAV, OBJ, CSV, PDF).
  5. Cold-reboot persistence verification of exported files in --full mode.

Never mutates the supplied --image file.
"""

import argparse
from dataclasses import dataclass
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
DEFAULT_MEMORY_MIB = 512
DEFAULT_TIMEOUT_S = 25.0

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


@dataclass(frozen=True)
class AppSpec:
    name: str
    category: str
    description: str
    export_fmt: str | None = None
    export_ext: str | None = None
    quick_gui: bool = False
    default_gui: bool = False
    prefer_exit: str = "q"  # "q" or "esc"


# Complete catalog of all 20 native ELF64 ArtCraft Creative Suite binaries.
ARTCRAFT_APPS: tuple[AppSpec, ...] = (
    # Suite Hub / Launcher
    AppSpec("artsuite", "hub", "Creative Suite Hub & Launcher",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    AppSpec("craftanything", "hub", "Unified Multi-Modal Studio",
            export_fmt="bmp", export_ext=".bmp",
            default_gui=True, prefer_exit="q"),
    # Raster / Painting / Photo / VFX / Procedural Textures
    AppSpec("artcraft", "raster", "Digital Painting Studio",
            export_fmt="bmp", export_ext=".bmp",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    AppSpec("photocraft", "raster", "Photo Editor & Color Grading",
            export_fmt="bmp", export_ext=".bmp",
            default_gui=True, prefer_exit="q"),
    AppSpec("effectcraft", "raster", "Visual Effects & Filter Pipeline",
            export_fmt="bmp", export_ext=".bmp",
            default_gui=True, prefer_exit="esc"),
    AppSpec("texturecraft", "raster", "Procedural Texture Generator",
            export_fmt="bmp", export_ext=".bmp",
            default_gui=True, prefer_exit="q"),
    # Vector / UI Prototyping / Graphic Design
    AppSpec("vectorcraft", "vector", "Vector Illustration Studio",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    AppSpec("figcraft", "vector", "UI Prototyping & Layout",
            default_gui=True, prefer_exit="q"),
    AppSpec("designcraft", "vector", "Graphic Design & Page Layout",
            prefer_exit="q"),
    # Office / Spreadsheets / Documents / Decks / PDF
    AppSpec("gridcraft", "office", "Spreadsheet & Formula Grid",
            export_fmt="csv", export_ext=".csv",
            quick_gui=True, default_gui=True, prefer_exit="esc"),
    AppSpec("wordcraft", "office", "Document & Word Processor",
            default_gui=True, prefer_exit="esc"),
    AppSpec("deckcraft", "office", "Slide Deck Authoring",
            prefer_exit="esc"),
    AppSpec("pdfcraft", "office", "PDF Viewer & Exporter",
            export_fmt="pdf", export_ext=".pdf",
            default_gui=True, prefer_exit="q"),
    # Audio / Music Synthesis
    AppSpec("soundcraft", "audio", "Audio Synthesizer & Sequencer",
            export_fmt="wav", export_ext=".wav",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    # 3D / CAD / Solid Modeling / Lighting / Materials
    AppSpec("cadcraft", "3d", "3D CAD & Mesh Modeler",
            export_fmt="obj", export_ext=".obj",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    AppSpec("solidcraft", "3d", "Parametric 3D Solid Modeler",
            prefer_exit="q"),
    AppSpec("lightcraft", "3d", "3D Studio Lighting Preview",
            default_gui=True, prefer_exit="q"),
    AppSpec("materialcraft", "3d", "PBR Material & Shader Editor",
            prefer_exit="q"),
    # Animation / Film / Video
    AppSpec("anicraft", "video", "2D Frame & Timeline Animation",
            quick_gui=True, default_gui=True, prefer_exit="q"),
    AppSpec("filmcraft", "video", "Video & Film Timeline Editor",
            prefer_exit="q"),
)

APP_BY_NAME: dict[str, AppSpec] = {app.name: app for app in ARTCRAFT_APPS}
ALL_APP_NAMES: tuple[str, ...] = tuple(app.name for app in ARTCRAFT_APPS)

# Required export artifacts verified in VibeFS (/home/user/).
QUICK_EXPORTS: tuple[tuple[str, str, str], ...] = (
    ("artcraft", "bmp", ".bmp"),
    ("soundcraft", "wav", ".wav"),
    ("cadcraft", "obj", ".obj"),
    ("gridcraft", "csv", ".csv"),
    ("pdfcraft", "pdf", ".pdf"),
)

DEFAULT_EXPORTS: tuple[tuple[str, str, str], ...] = (
    ("artcraft", "bmp", ".bmp"),
    ("effectcraft", "bmp", ".bmp"),
    ("texturecraft", "bmp", ".bmp"),
    ("soundcraft", "wav", ".wav"),
    ("cadcraft", "obj", ".obj"),
    ("gridcraft", "csv", ".csv"),
    ("pdfcraft", "pdf", ".pdf"),
)

FATAL_LOG_MARKERS: tuple[str, ...] = (
    "KERNEL FAULT",
    "ELF64: fault",
    "ELF64: timed out",
    "Triple fault",
)

# ArtCraft Dark Studio palette colors from user/art_gfx.h (diagnostic hint only).
STUDIO_COLORS: frozenset[tuple[int, int, int]] = frozenset({
    (0x10, 0x14, 0x1d),  # AG_BG
    (0x18, 0x1f, 0x2d),  # AG_PANEL
    (0x21, 0x2a, 0x3d),  # AG_PANEL2
    (0x0b, 0x0f, 0x17),  # AG_WELL
    (0x16, 0x1d, 0x2b),  # topbar left
    (0x1e, 0x28, 0x40),  # topbar right
    (0x0d, 0x12, 0x1b),  # statusbar
    (0x38, 0xbd, 0xf8),  # AG_ACCENT
    (0xe8, 0xee, 0xf8),  # AG_TEXT
})


def log_step(msg: str) -> None:
    print(f"[artcraft-qa] {msg}", flush=True)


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
    """Verify that a graphical app rendered a real, non-blank canvas region.

    Compares the desktop interior before and after launch (excluding top bar
    and bottom taskbar/dock so clock ticks do not skew metrics) and checks
    changed area, bounding box dimensions, color richness, and luminance.
    """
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
            "bbox": None,
            "distinct_colors": 0,
            "non_black_ratio": 0.0,
            "bright_samples": 0,
            "studio_chrome_hits": 0,
        }

    bw = max_x - min_x + 1
    bh = max_y - min_y + 1

    # Sample inside the changed canvas bounding box at stride 3 for color richness.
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
    if changed_samples < 400:
        reasons.append(f"too few changed samples ({changed_samples} < 400)")
    if bw < 180 or bh < 100:
        reasons.append(f"changed canvas box too small ({bw}x{bh})")
    if len(distinct) < 6:
        reasons.append(f"too few distinct colors ({len(distinct)} < 6; appears blank/flat)")
    if non_black_ratio < 0.05:
        reasons.append(f"canvas appears mostly black (non_black={non_black_ratio:.3f})")
    if bright < 30:
        reasons.append(f"too few lit UI/artwork pixels (bright={bright} < 30)")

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


def parse_hex_dump_bytes(output: str) -> bytes:
    """Parse `run hex -v -n N FILE` output back into exact raw bytes."""
    out = bytearray()
    row_re = re.compile(r"^[0-9a-f]{8}  ([0-9a-f ]{1,56})  \|")
    for line in output.splitlines():
        m = row_re.match(line.strip())
        if not m:
            continue
        for token in m.group(1).split():
            if len(token) == 2:
                out.append(int(token, 16))
    return bytes(out)


class ArtCraftVM(VM):
    """Extended VM harness for ELF64 ArtCraft CLI, canvas, and file export tests."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def __init__(self, *args, save_screenshots: bool = False, accel: str = "kvm", **kwargs):
        self.save_screenshots = save_screenshots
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

    def wait_any(
        self,
        needles: tuple[str, ...] | list[str],
        seconds: float = 15.0,
        start: int = 0,
    ) -> tuple[str | None, str]:
        """Wait until any substring in needles appears in the serial log after start."""
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            chunk = self.log()[start:]
            for needle in needles:
                if needle in chunk:
                    return needle, chunk
            if self.process.poll() is not None:
                raise AssertionError("VM stopped unexpectedly:\n" + self.log()[-3000:])
            time.sleep(0.05)
        return None, self.log()[start:]

    def wait_elf64_event(self, start: int, timeout: float = 20.0) -> tuple[str, object, str]:
        """Wait for an ELF64 process to exit, cancel, open a canvas, fault, or time out."""
        deadline = time.monotonic() + timeout
        exit_re = re.compile(r"ELF64: exit (\d+)\n")
        fault_re = re.compile(r"ELF64: fault (\d+)\n")
        canvas_re = re.compile(r"Canvas:\s*(\d+)x(\d+)\n")
        while time.monotonic() < deadline:
            chunk = self.log()[start:]
            if "KERNEL FAULT" in chunk:
                return "kernel_fault", None, chunk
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
            if self.process.poll() is not None:
                raise AssertionError("VM stopped unexpectedly:\n" + self.log()[-3000:])
            time.sleep(0.05)
        return "wait_timeout", None, self.log()[start:]

    def wait_elf64_stop(self, start: int, timeout: float = 10.0) -> tuple[str, object, str]:
        """Wait for an already-running ELF64 process to exit or cancel."""
        deadline = time.monotonic() + timeout
        exit_re = re.compile(r"ELF64: exit (\d+)\n")
        fault_re = re.compile(r"ELF64: fault (\d+)\n")
        while time.monotonic() < deadline:
            chunk = self.log()[start:]
            if "KERNEL FAULT" in chunk:
                return "kernel_fault", None, chunk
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
                raise AssertionError("VM stopped unexpectedly:\n" + self.log()[-3000:])
            time.sleep(0.05)
        return "wait_timeout", None, self.log()[start:]

    def run_cli(self, command: str, timeout: float = 20.0) -> tuple[str, object, str]:
        """Invoke `run <command>` and report exit/canvas/fault immediately."""
        start = len(self.log())
        self.shell("run " + command)
        return self.wait_elf64_event(start, timeout=timeout)

    def stop_active_canvas(self, prefer: str = "q", timeout: float = 10.0) -> tuple[str, str]:
        """Exit an active graphical canvas app cleanly via q or Esc."""
        start = len(self.log())
        if prefer == "q":
            self.key("q", 0.25)
            kind, detail, chunk = self.wait_elf64_stop(start, timeout=2.0 if self.accel == "kvm" else 3.0)
            if kind == "exit" and detail == 0:
                return "q", "exit 0"
            if kind == "cancelled":
                return "q", "cancelled"
            if kind in ("fault", "kernel_fault", "timed_out"):
                raise AssertionError(f"App crashed while exiting via 'q': {kind} {detail}\n{chunk[-2000:]}")
            # App did not bind 'q' to quit (e.g. text/grid input mode); use Esc.
            self.key("esc", 0.25)
            kind, detail, chunk = self.wait_elf64_stop(start, timeout=timeout)
            if kind == "cancelled":
                return "esc", "cancelled"
            if kind == "exit" and detail == 0:
                return "esc", "exit 0"
            raise AssertionError(
                f"App failed to exit cleanly after 'q' then 'esc': {kind} {detail}\n{chunk[-2000:]}"
            )

        self.key("esc", 0.25)
        kind, detail, chunk = self.wait_elf64_stop(start, timeout=timeout)
        if kind == "cancelled":
            return "esc", "cancelled"
        if kind == "exit" and detail == 0:
            return "esc", "exit 0"
        raise AssertionError(
            f"App failed to exit cleanly via 'esc': {kind} {detail}\n{chunk[-2000:]}"
        )

    def pointer(self, x: int, y: int, width: int, height: int, down: bool | None = None) -> None:
        if "absolute pointer enabled" not in self.log():
            return
        x = max(0, min(width - 1, x))
        y = max(0, min(height - 1, y))
        events = [
            {"type": "abs", "data": {"axis": "x", "value": x * 32767 // max(1, width - 1)}},
            {"type": "abs", "data": {"axis": "y", "value": y * 32767 // max(1, height - 1)}},
        ]
        if down is not None:
            events.append({"type": "btn", "data": {"button": "left", "down": down}})
        self.command("input-send-event", {"events": events})
        time.sleep(0.1)

    def capture_frame(self, name: str, persist: bool = False) -> tuple[int, int, bytes, Path | None]:
        """Take a QMP screendump; save .ppm + .png into self.output when persist=True."""
        time.sleep(0.2)
        if persist and self.save_screenshots:
            ppm_path = self.output / f"{name}.ppm"
        else:
            ppm_path = Path(self.tmp.name) / f"{name}.ppm"
        self.command("screendump", {"filename": str(ppm_path)})
        data = ppm_path.read_bytes()
        width, height, pixels = parse_ppm(data)
        saved_path = None
        if persist and self.save_screenshots:
            png_path = ppm_path.with_suffix(".png")
            save_png(png_path, width, height, pixels)
            if not png_path.is_file() or png_path.stat().st_size == 0:
                raise AssertionError(f"Failed to write PNG screenshot {png_path}")
            saved_path = png_path
        return width, height, pixels, saved_path

    def assert_shell_alive(self, tag: str, timeout: float = 12.0) -> None:
        marker = f"ac-alive-{tag}"
        self.shell(f"echo {marker}", f"\n{marker}\n", timeout=timeout)

    def assert_no_fault(self, stage: str) -> None:
        log = self.log()
        for marker in FATAL_LOG_MARKERS:
            if marker in log:
                raise AssertionError(
                    f"Fatal marker {marker!r} detected during {stage}:\n{log[-4000:]}"
                )

    def list_home_user(self) -> dict[str, tuple[str, int]]:
        """Return {lowercase_name: (stored_name, size_bytes)} for files in /home/user."""
        marker = "ac-ls-end"
        out = self.shell(f"ls /home/user; echo {marker}", f"\n{marker}\n", timeout=15.0)
        files: dict[str, tuple[str, int]] = {}
        line_re = re.compile(r"^FILE\s+(\S+)\s+(\d+)B\s*$")
        for line in out.splitlines():
            m = line_re.match(line.strip())
            if m:
                name = m.group(1)
                size = int(m.group(2))
                files[name.lower()] = (name, size)
        return files

    def remove_if_exists(self, path: str) -> None:
        name = Path(path).name.lower()
        if name in self.list_home_user():
            self.shell(f"rm {path}", "OK", timeout=10.0)

    def read_file_head_bytes(self, path: str, nbytes: int = 64) -> bytes:
        kind, code, out = self.run_cli(f"hex -v -n {nbytes} {path}", timeout=20.0)
        if kind != "exit" or code != 0:
            raise AssertionError(f"`run hex -v -n {nbytes} {path}` failed ({kind} {code}):\n{out}")
        raw = parse_hex_dump_bytes(out)
        if not raw:
            raise AssertionError(f"Parsed 0 bytes from `run hex` output for {path}:\n{out}")
        return raw

    def read_file_text_slice(self, path: str, head_lines: int = 35, tail_lines: int = 15) -> str:
        m1 = "ac-head-end"
        m2 = "ac-tail-end"
        h_out = self.shell(f"head {path} {head_lines}; echo {m1}", f"\n{m1}\n", timeout=15.0)
        t_out = self.shell(f"tail {path} {tail_lines}; echo {m2}", f"\n{m2}\n", timeout=15.0)
        return h_out + "\n" + t_out


def verify_inventory(vm: ArtCraftVM) -> dict[str, int]:
    """Phase 1: Confirm all 19 ArtCraft binaries exist in /bin/ and are valid ELF64."""
    log_step("1/4 Verifying all 19 ArtCraft ELF64 binaries in /bin/")

    boot_log = vm.log()
    if "AppFS mounted" not in boot_log:
        raise AssertionError("AppFS did not mount during boot:\n" + boot_log[-2000:])
    if "ELF64: ready" not in boot_log:
        raise AssertionError("ELF64 runtime is not ready:\n" + boot_log[-2000:])

    # Check `programs` listing first.
    progs_out = vm.shell("programs; echo ac-progs-done", "\nac-progs-done\n", timeout=20.0)
    truncated = "Only the first 128 entries are shown." in progs_out
    if not truncated:
        missing_in_programs = [name for name in ALL_APP_NAMES if f"/bin/{name}" not in progs_out]
        if missing_in_programs:
            raise AssertionError(
                f"`programs` missing {len(missing_in_programs)} ArtCraft binaries: "
                f"{missing_in_programs}\n{progs_out}"
            )

    # Validate ELF64 headers and file sizes for all 19 binaries via batched `run file`.
    sizes: dict[str, int] = {}
    batch: list[str] = []
    batches: list[list[str]] = []
    for name in ALL_APP_NAMES:
        token = f"/bin/{name}"
        candidate = "run file " + " ".join(batch + [token])
        if batch and len(candidate) >= 118:
            batches.append(batch)
            batch = [token]
        else:
            batch.append(token)
    if batch:
        batches.append(batch)

    file_re = re.compile(r"^(/bin/[a-z0-9_]+):\s+ELF64 x86-64 executable,\s+(\d+)\s+bytes\s*$")
    for group in batches:
        cmd = "file " + " ".join(group)
        kind, code, out = vm.run_cli(cmd, timeout=25.0)
        if kind != "exit" or code != 0:
            raise AssertionError(f"`run {cmd}` failed ({kind} {code}):\n{out}")
        for line in out.splitlines():
            m = file_re.match(line.strip())
            if m:
                app_name = Path(m.group(1)).name
                sizes[app_name] = int(m.group(2))

    missing_elf = [name for name in ALL_APP_NAMES if name not in sizes]
    if missing_elf:
        raise AssertionError(f"Missing or non-ELF64 ArtCraft binaries: {missing_elf}")
    tiny = {k: v for k, v in sizes.items() if v < 512}
    if tiny:
        raise AssertionError(f"Suspiciously small ELF64 binaries: {tiny}")

    vm.assert_no_fault("phase 1 (inventory)")
    log_step(f"    OK: all {len(sizes)}/19 binaries verified as valid ELF64 x86-64 executables")
    return sizes


def extract_cli_stdout(raw_output: str, cmd_sent: str) -> str:
    """Strip shell echo and ELF64 lifecycle lines to isolate program stdout."""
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


def probe_cli_modes(
    vm: ArtCraftVM,
    apps: list[AppSpec],
    keep_export_apps: set[str],
    timeout: float,
) -> tuple[dict[str, dict], dict[str, list[str]]]:
    """Phase 2: Exercise --help and --self-test where supported on selected apps."""
    log_step(f"2/4 Checking --help and --self-test CLI modes ({len(apps)} apps)")
    cli_results: dict[str, dict] = {}
    self_test_artifacts: dict[str, list[str]] = {}

    for app in apps:
        info: dict[str, object] = {}

        # 2a. --help check
        help_cmd = f"{app.name} --help"
        kind, detail, out = vm.run_cli(help_cmd, timeout=timeout)
        help_text = ""
        if kind == "canvas":
            # App launches directly into GUI without CLI --help handler.
            method, _ = vm.stop_active_canvas(prefer="esc", timeout=10.0)
            info["help"] = f"gui_default (stopped via {method})"
        elif kind == "exit":
            help_text = extract_cli_stdout(out, "run " + help_cmd)
            if detail == 0:
                if not help_text:
                    raise AssertionError(f"`run {help_cmd}` exited 0 with empty help output:\n{out}")
                info["help"] = "cli_ok"
            else:
                info["help"] = f"exit_{detail}"
        else:
            raise AssertionError(f"`run {help_cmd}` failed abnormally ({kind} {detail}):\n{out}")

        info["help_text"] = help_text

        # 2b. --self-test check (required to pass if advertised in --help; probed safely otherwise)
        advertises_selftest = bool(re.search(r"--self-test\b", help_text, re.IGNORECASE))
        before_files = vm.list_home_user()
        st_cmd = f"{app.name} --self-test"
        kind, detail, out = vm.run_cli(st_cmd, timeout=timeout)
        if kind == "canvas":
            method, _ = vm.stop_active_canvas(prefer="esc", timeout=10.0)
            if advertises_selftest:
                raise AssertionError(
                    f"{app.name} advertised --self-test in --help but opened GUI canvas instead"
                )
            info["self_test"] = f"gui_only (stopped via {method})"
        elif kind == "exit":
            st_stdout = extract_cli_stdout(out, "run " + st_cmd)
            if detail == 0:
                if re.search(r"\bFAIL\b", st_stdout):
                    raise AssertionError(
                        f"`run {st_cmd}` exited 0 but reported FAIL:\n{st_stdout}"
                    )
                info["self_test"] = "pass"
            else:
                unknown_opt = bool(
                    re.search(r"unknown|usage:|invalid option|unrecognized", st_stdout, re.IGNORECASE)
                )
                if advertises_selftest or not unknown_opt:
                    raise AssertionError(
                        f"`run {st_cmd}` failed with exit {detail}:\n{out}"
                    )
                info["self_test"] = "unsupported"
        else:
            raise AssertionError(f"`run {st_cmd}` failed abnormally ({kind} {detail}):\n{out}")

        after_files = vm.list_home_user()
        created = [
            f"/home/user/{after_files[k][0]}"
            for k in sorted(after_files.keys() - before_files.keys())
        ]
        if created:
            if app.name in keep_export_apps:
                self_test_artifacts[app.name] = created
            else:
                # Reclaim VibeFS node slots (FS_MAX_NODES = 64) for non-export scratch files.
                for path in created:
                    vm.remove_if_exists(path)
            info["self_test_created"] = created

        vm.assert_no_fault(f"phase 2 CLI ({app.name})")
        cli_results[app.name] = info

    passed_st = sum(1 for v in cli_results.values() if v.get("self_test") == "pass")
    passed_help = sum(1 for v in cli_results.values() if v.get("help") == "cli_ok")
    log_step(
        f"    OK: CLI probed on {len(apps)} apps "
        f"(--help cli_ok: {passed_help}, --self-test pass: {passed_st})"
    )
    return cli_results, self_test_artifacts


def exercise_live_gui_app(
    vm: ArtCraftVM,
    app: AppSpec,
    timeout: float,
    interactive_click: bool = False,
    screenshot_suffix: str = "live",
    exit_override: str | None = None,
) -> dict:
    """Launch a graphical ArtCraft app, verify non-blank canvas render, and exit cleanly."""
    vm.assert_shell_alive(f"pre-{app.name}", timeout=12.0)
    bw, bh, before_rgb, _ = vm.capture_frame(f"pre-{app.name}", persist=False)

    start = len(vm.log())
    vm.shell(f"run {app.name}")
    kind, detail, out = vm.wait_elf64_event(start, timeout=timeout)
    if kind != "canvas":
        raise AssertionError(
            f"Live launch `run {app.name}` did not open graphical canvas "
            f"(got {kind} {detail}):\n{out[-2000:]}"
        )
    canvas_w, canvas_h = detail  # type: ignore[misc]

    # Wait for initial frame render and verify non-blank canvas.
    render_wait = 0.45 if vm.accel == "kvm" else 0.90
    time.sleep(render_wait)
    shot_name = f"{app.name}-{screenshot_suffix}"
    aw, ah, after_rgb, saved_png = vm.capture_frame(shot_name, persist=True)
    if (aw, ah) != (bw, bh):
        raise AssertionError(f"Framebuffer resolution changed unexpectedly: {bw}x{bh} -> {aw}x{ah}")

    metrics = analyze_canvas_frame(before_rgb, after_rgb, aw, ah)
    if not metrics["ok"]:
        # Retry once in case heavy software 3D/texture render was still completing.
        time.sleep(0.75 if vm.accel == "kvm" else 1.50)
        aw, ah, after_rgb, saved_png = vm.capture_frame(shot_name, persist=True)
        metrics = analyze_canvas_frame(before_rgb, after_rgb, aw, ah)
    if not metrics["ok"]:
        try:
            vm.stop_active_canvas(prefer="esc", timeout=6.0)
        except AssertionError:
            pass
        raise AssertionError(
            f"{app.name} canvas failed non-blank render check: {metrics['reason']} "
            f"(metrics={metrics})"
        )

    # Optional safe interactive pointer click inside the canvas interior.
    clicked = False
    if interactive_click and metrics["bbox"]:
        bx, by, box_w, box_h = metrics["bbox"]
        cx = bx + box_w // 2
        cy = by + (box_h * 55) // 100
        vm.pointer(cx, cy, aw, ah, True)
        vm.pointer(cx, cy, aw, ah, False)
        vm.pointer(aw - 2, ah - 2, aw, ah, None)
        time.sleep(0.2)
        vm.assert_no_fault(f"interactive click in {app.name}")
        clicked = True

    prefer_exit = exit_override or app.prefer_exit
    exit_key, exit_status = vm.stop_active_canvas(prefer=prefer_exit, timeout=10.0)
    vm.assert_shell_alive(f"post-{app.name}", timeout=12.0)
    vm.assert_no_fault(f"live GUI {app.name}")

    result = {
        "canvas": f"{canvas_w}x{canvas_h}",
        "exit_key": exit_key,
        "exit_status": exit_status,
        "interactive_click": clicked,
        "metrics": metrics,
    }
    if saved_png is not None:
        result["screenshot"] = str(saved_png)
    return result


def verify_live_gui(
    vm: ArtCraftVM,
    gui_apps: list[AppSpec],
    mode: str,
    timeout: float,
) -> dict[str, dict]:
    """Phase 3: Live graphical launch, canvas render verification, and clean exit."""
    log_step(f"3/4 Launching {len(gui_apps)} live graphical ArtCraft apps ({mode} mode)")
    gui_results: dict[str, dict] = {}
    tested_q_exit = False
    tested_esc_exit = False

    for app in gui_apps:
        res = exercise_live_gui_app(
            vm,
            app,
            timeout=timeout,
            interactive_click=(mode == "full"),
        )
        gui_results[app.name] = res
        if res["exit_key"] == "q":
            tested_q_exit = True
        if res["exit_key"] == "esc":
            tested_esc_exit = True
        log_step(
            f"    GUI OK: {app.name:<14} canvas={res['canvas']} "
            f"colors={res['metrics']['distinct_colors']:>4} "
            f"exit={res['exit_key']}({res['exit_status']})"
        )

    # Guarantee explicit Esc cancellation path is exercised even if every app exited on 'q'.
    if gui_apps and not tested_esc_exit:
        probe_app = APP_BY_NAME["artcraft"] if "artcraft" in gui_results else gui_apps[0]
        esc_res = exercise_live_gui_app(
            vm,
            probe_app,
            timeout=timeout,
            interactive_click=False,
            screenshot_suffix="esc-check",
            exit_override="esc",
        )
        gui_results[probe_app.name]["esc_recheck"] = esc_res["exit_status"]
        tested_esc_exit = True
        log_step(f"    ESC OK: {probe_app.name} stopped cleanly via esc ({esc_res['exit_status']})")

    if not (tested_q_exit or tested_esc_exit):
        raise AssertionError("Neither q nor Esc exit path was exercised")
    return gui_results


def discover_cli_export_commands(app_name: str, help_text: str, target_path: str) -> list[str]:
    """Infer candidate CLI export commands from --help text plus standard conventions."""
    candidates: list[str] = []

    def add(cmd: str) -> None:
        if cmd not in candidates and len("run " + cmd) < 126:
            candidates.append(cmd)

    # Parse advertised export/save/render/output flags from --help output.
    flag_with_arg = re.findall(
        r"(--(?:export[a-z0-9-]*|save[a-z0-9-]*|render[a-z0-9-]*|write[a-z0-9-]*|"
        r"dump[a-z0-9-]*|output|out)|-[oe])\s*(=|\s+)(?:<[^>]+>|\[[^\]]+\]|"
        r"[A-Z][A-Z0-9_./-]*|file|path|out|/home/\S+)",
        help_text,
        re.IGNORECASE,
    )
    for flag, sep in flag_with_arg:
        if sep == "=":
            add(f"{app_name} {flag}={target_path}")
        add(f"{app_name} {flag} {target_path}")

    flag_bare = re.findall(
        r"(--(?:export[a-z0-9-]*|batch[a-z0-9-]*|headless|demo-export|render[a-z0-9-]*))\b",
        help_text,
        re.IGNORECASE,
    )
    for flag in flag_bare:
        add(f"{app_name} {flag} {target_path}")
        add(f"{app_name} {flag}")

    if re.search(r"\bexport\s+(?:<[^>]+>|[A-Z_]+|file|path|/home/)", help_text, re.IGNORECASE):
        add(f"{app_name} export {target_path}")

    # Standard fallback CLI conventions.
    add(f"{app_name} --export {target_path}")
    add(f"{app_name} --export")
    add(f"{app_name} --save {target_path}")
    add(f"{app_name} -o {target_path}")
    return candidates


def discover_export_hotkeys(help_text: str) -> list[str]:
    """Extract likely interactive Save/Export hotkeys from --help plus defaults."""
    keys: list[str] = []

    def add(k: str) -> None:
        if k not in keys:
            keys.append(k)

    for line in help_text.splitlines():
        if not re.search(r"\b(save|export|write|bmp|wav|obj|csv|pdf)\b", line, re.IGNORECASE):
            continue
        if re.search(r"ctrl\+s|ctrl-s|\^s", line, re.IGNORECASE):
            add("ctrl-s")
        for m in re.finditer(r"(?:\[|\b)([a-zA-Z])(?:\]|\s*[:=-])\s*(?:save|export|write)", line, re.IGNORECASE):
            add(m.group(1).lower())
        for m in re.finditer(r"(?:save|export|write)[^a-zA-Z0-9]{0,6}\[?([a-zA-Z])\]?", line, re.IGNORECASE):
            ch = m.group(1).lower()
            if ch in ("s", "e", "w", "x", "p", "b"):
                add(ch)

    for default_key in ("s", "e", "ctrl-s"):
        add(default_key)
    return keys


def find_exported_file(
    before_files: dict[str, tuple[str, int]],
    after_files: dict[str, tuple[str, int]],
    target_path: str,
    expected_ext: str,
    output_text: str = "",
) -> tuple[str, int] | None:
    """Locate a newly created export file under /home/user matching expected_ext."""
    target_key = Path(target_path).name.lower()
    if target_key in after_files and after_files[target_key][1] > 0:
        stored, size = after_files[target_key]
        return f"/home/user/{stored}", size

    ext = expected_ext.lower()
    new_keys = [k for k in sorted(after_files.keys() - before_files.keys()) if k.endswith(ext)]
    if new_keys:
        stored, size = after_files[new_keys[0]]
        return f"/home/user/{stored}", size

    # Also check any /home/user/...<ext> path explicitly printed by the app.
    path_re = re.compile(r"(/home/user/[A-Za-z0-9._-]+" + re.escape(ext) + r")\b", re.IGNORECASE)
    for m in path_re.finditer(output_text):
        key = Path(m.group(1)).name.lower()
        if key in after_files and after_files[key][1] > 0:
            stored, size = after_files[key]
            return f"/home/user/{stored}", size

    return None


def validate_exported_artifact(vm: ArtCraftVM, path: str, fmt: str, size: int) -> dict:
    """Strictly verify magic bytes, binary headers, or structural syntax of an exported file."""
    if fmt == "bmp":
        if size < 54:
            raise AssertionError(f"Exported BMP {path} is too small ({size} bytes < 54)")
        raw = vm.read_file_head_bytes(path, nbytes=64)
        if len(raw) < 30 or raw[:2] != b"BM":
            raise AssertionError(f"Exported BMP {path} missing 'BM' magic: {raw[:16]!r}")
        file_len = struct.unpack_from("<I", raw, 2)[0]
        pixel_off = struct.unpack_from("<I", raw, 10)[0]
        dib_size = struct.unpack_from("<I", raw, 14)[0]
        bmp_w, bmp_h = struct.unpack_from("<ii", raw, 18)
        planes, bpp = struct.unpack_from("<HH", raw, 26)
        if dib_size not in (40, 52, 56, 108, 124):
            raise AssertionError(f"Exported BMP {path} has invalid DIB header size {dib_size}")
        if bmp_w <= 0 or bmp_w > 4096 or bmp_h == 0 or abs(bmp_h) > 4096:
            raise AssertionError(f"Exported BMP {path} has invalid dimensions {bmp_w}x{bmp_h}")
        if planes != 1 or bpp not in (8, 24, 32):
            raise AssertionError(f"Exported BMP {path} has invalid planes/bpp ({planes}/{bpp})")
        if pixel_off < 54 or file_len < 54:
            raise AssertionError(
                f"Exported BMP {path} has invalid header offsets (size={file_len}, off={pixel_off})"
            )
        return {
            "path": path,
            "format": "bmp",
            "size": size,
            "magic": "BM",
            "details": f"{bmp_w}x{abs(bmp_h)} {bpp}bpp",
        }

    if fmt == "wav":
        if size < 44:
            raise AssertionError(f"Exported WAV {path} is too small ({size} bytes < 44)")
        kind, code, file_out = vm.run_cli(f"file {path}", timeout=15.0)
        if kind != "exit" or code != 0 or "WAV audio" not in file_out:
            raise AssertionError(f"`run file {path}` did not identify WAV audio:\n{file_out}")
        raw = vm.read_file_head_bytes(path, nbytes=64)
        if len(raw) < 44 or raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
            raise AssertionError(f"Exported WAV {path} missing RIFF/WAVE magic: {raw[:16]!r}")
        if b"fmt " not in raw[:36] or b"data" not in raw[:64]:
            raise AssertionError(f"Exported WAV {path} missing fmt/data chunks: {raw[:48]!r}")
        audio_fmt, channels, sample_rate = struct.unpack_from("<HHI", raw, 20)
        bits_per_sample = struct.unpack_from("<H", raw, 34)[0]
        if audio_fmt != 1 or channels < 1 or channels > 2 or sample_rate < 4000:
            raise AssertionError(
                f"Exported WAV {path} has unexpected PCM header "
                f"(fmt={audio_fmt}, ch={channels}, rate={sample_rate}, bits={bits_per_sample})"
            )
        return {
            "path": path,
            "format": "wav",
            "size": size,
            "magic": "RIFF/WAVE",
            "details": f"PCM {channels}ch {sample_rate}Hz {bits_per_sample}bit",
        }

    if fmt == "pdf":
        if size < 80:
            raise AssertionError(f"Exported PDF {path} is too small ({size} bytes < 80)")
        raw = vm.read_file_head_bytes(path, nbytes=32)
        if not raw.startswith(b"%PDF-1."):
            raise AssertionError(f"Exported PDF {path} missing '%PDF-1.' magic: {raw[:16]!r}")
        header_line = raw.split(b"\n", 1)[0].split(b"\r", 1)[0].decode("ascii", errors="replace")
        text_slice = vm.read_file_text_slice(path, head_lines=25, tail_lines=15)
        if "%%EOF" not in text_slice:
            raise AssertionError(f"Exported PDF {path} missing %%EOF trailer:\n{text_slice}")
        if "obj" not in text_slice and "trailer" not in text_slice:
            raise AssertionError(f"Exported PDF {path} missing PDF object/trailer markers:\n{text_slice}")
        return {
            "path": path,
            "format": "pdf",
            "size": size,
            "magic": header_line,
            "details": "PDF with %%EOF trailer",
        }

    if fmt == "obj":
        if size < 24:
            raise AssertionError(f"Exported OBJ {path} is too small ({size} bytes < 24)")
        text_slice = vm.read_file_text_slice(path, head_lines=50, tail_lines=35)
        has_vertex = bool(re.search(r"(?m)^\s*v\s+-?\d", text_slice))
        has_prim = bool(re.search(r"(?m)^\s*[fl]\s+\d", text_slice))
        if not has_vertex:
            raise AssertionError(f"Exported OBJ {path} missing 'v <x> <y> <z>' vertices:\n{text_slice}")
        if not has_prim:
            raise AssertionError(f"Exported OBJ {path} missing 'f '/'l ' faces/edges:\n{text_slice}")
        return {
            "path": path,
            "format": "obj",
            "size": size,
            "magic": "v / f",
            "details": "Wavefront OBJ vertices and faces",
        }

    if fmt == "csv":
        if size < 8:
            raise AssertionError(f"Exported CSV {path} is too small ({size} bytes < 8)")
        text_slice = vm.read_file_text_slice(path, head_lines=25, tail_lines=10)
        csv_lines = [
            ln.strip()
            for ln in text_slice.splitlines()
            if "," in ln and "ac-head-end" not in ln and "ac-tail-end" not in ln
            and not ln.strip().startswith(("head ", "tail "))
        ]
        if len(csv_lines) < 2:
            raise AssertionError(f"Exported CSV {path} has fewer than 2 comma-separated rows:\n{text_slice}")
        cols = len(csv_lines[0].split(","))
        return {
            "path": path,
            "format": "csv",
            "size": size,
            "magic": "CSV",
            "details": f"{len(csv_lines)}+ rows, {cols} cols",
        }

    raise ValueError(f"Unsupported export format {fmt!r}")


def trigger_and_verify_export(
    vm: ArtCraftVM,
    app_name: str,
    fmt: str,
    ext: str,
    help_text: str,
    self_test_files: list[str],
    timeout: float,
) -> dict:
    """Produce a real exported file under /home/user/ via CLI or GUI and validate it."""
    target_path = f"/home/user/qa-{app_name}{ext}"
    vm.remove_if_exists(target_path)

    exported: tuple[str, int] | None = None
    via = ""

    # Tier 1: Try CLI export commands inferred from --help and standard conventions.
    for cmd in discover_cli_export_commands(app_name, help_text, target_path):
        before = vm.list_home_user()
        kind, detail, out = vm.run_cli(cmd, timeout=timeout)
        if kind == "canvas":
            vm.stop_active_canvas(prefer="esc", timeout=10.0)
            vm.assert_shell_alive(f"exp-cli-esc-{app_name}", timeout=10.0)
            continue
        if kind in ("fault", "kernel_fault", "timed_out"):
            raise AssertionError(f"Export command `run {cmd}` failed ({kind} {detail}):\n{out}")
        after = vm.list_home_user()
        found = find_exported_file(before, after, target_path, ext, out)
        if found is not None:
            exported = found
            via = f"cli: run {cmd}"
            break

    # Tier 2: Check if --self-test already created a matching artifact in /home/user/.
    if exported is None and self_test_files:
        cur = vm.list_home_user()
        for path in self_test_files:
            key = Path(path).name.lower()
            if key.endswith(ext.lower()) and key in cur and cur[key][1] > 0:
                exported = (f"/home/user/{cur[key][0]}", cur[key][1])
                via = "cli: --self-test"
                break

    # Tier 3: Interactive GUI export using hotkeys while the app is open on the canvas.
    if exported is None:
        before = vm.list_home_user()
        start = len(vm.log())
        vm.shell(f"run {app_name}")
        kind, detail, out = vm.wait_elf64_event(start, timeout=timeout)
        if kind != "canvas":
            raise AssertionError(
                f"Interactive export fallback failed to open canvas for {app_name} "
                f"({kind} {detail}):\n{out[-2000:]}"
            )
        time.sleep(0.45 if vm.accel == "kvm" else 0.85)
        hotkeys = discover_export_hotkeys(help_text)
        exited_early = False
        for key_name in hotkeys:
            vm.key(key_name, 0.35)
            time.sleep(0.25 if vm.accel == "kvm" else 0.5)
            cur_log = vm.log()[start:]
            if "ELF64: exit " in cur_log or "ELF64: cancelled" in cur_log:
                exited_early = True
                break
        if not exited_early:
            vm.stop_active_canvas(prefer="esc", timeout=10.0)
        vm.assert_shell_alive(f"exp-gui-{app_name}", timeout=12.0)
        after = vm.list_home_user()
        found = find_exported_file(before, after, target_path, ext, vm.log()[start:])
        if found is not None:
            exported = found
            via = f"gui hotkey ({','.join(hotkeys)})"

    if exported is None:
        cur = vm.list_home_user()
        raise AssertionError(
            f"Failed to produce exported {fmt.upper()} (*{ext}) artifact from {app_name}. "
            f"Files currently in /home/user: {sorted(v[0] for v in cur.values())}"
        )

    path, size = exported
    verified = validate_exported_artifact(vm, path, fmt, size)
    verified["app"] = app_name
    verified["via"] = via
    vm.assert_no_fault(f"phase 4 export ({app_name} -> {path})")
    return verified


def verify_exports(
    vm: ArtCraftVM,
    export_plan: list[tuple[str, str, str]],
    cli_results: dict[str, dict],
    self_test_artifacts: dict[str, list[str]],
    timeout: float,
) -> list[dict]:
    """Phase 4: Trigger and validate real file exports in VibeFS (/home/user/)."""
    log_step(f"4/4 Verifying {len(export_plan)} real VibeFS file exports in /home/user/")
    verified_list: list[dict] = []
    for app_name, fmt, ext in export_plan:
        help_text = str(cli_results.get(app_name, {}).get("help_text", ""))
        st_files = self_test_artifacts.get(app_name, [])
        res = trigger_and_verify_export(vm, app_name, fmt, ext, help_text, st_files, timeout)
        verified_list.append(res)
        log_step(
            f"    EXPORT OK: {app_name:<12} -> {res['path']} "
            f"({res['size']}B, {res['magic']}, {res['details']}) [{res['via']}]"
        )
    return verified_list


def verify_reboot_persistence(vm: ArtCraftVM, exported_artifacts: list[dict]) -> None:
    """In --full mode, re-verify exported VibeFS files after a cold QEMU reboot."""
    log_step(f"5/5 Verifying {len(exported_artifacts)} exported artifacts after cold reboot")
    home_files = vm.list_home_user()
    for art in exported_artifacts:
        key = Path(art["path"]).name.lower()
        if key not in home_files:
            raise AssertionError(
                f"Exported file {art['path']} vanished after cold reboot! "
                f"Present: {sorted(v[0] for v in home_files.values())}"
            )
        stored, size = home_files[key]
        if size != art["size"]:
            raise AssertionError(
                f"Exported file {art['path']} changed size across reboot: {art['size']} -> {size}"
            )
        validate_exported_artifact(vm, f"/home/user/{stored}", art["format"], size)
    vm.capture_frame("artcraft-reboot-verified", persist=True)
    vm.assert_no_fault("cold reboot persistence")
    log_step("    OK: all exported VibeFS artifacts persisted intact across cold reboot")


def select_apps(args: argparse.Namespace) -> tuple[str, list[AppSpec], list[AppSpec], list[tuple[str, str, str]]]:
    """Compute mode, CLI app list, live GUI app list, and export verification plan."""
    if args.quick:
        mode = "quick"
    elif args.full:
        mode = "full"
    else:
        mode = "default"

    if args.apps:
        requested = [a.strip() for a in args.apps.split(",") if a.strip()]
        unknown = [a for a in requested if a not in APP_BY_NAME]
        if unknown:
            raise SystemExit(
                f"ERROR: unknown ArtCraft app(s): {', '.join(unknown)}. "
                f"Valid apps: {', '.join(ALL_APP_NAMES)}"
            )
        selected = [APP_BY_NAME[a] for a in requested]
        cli_apps = selected
        gui_apps = selected
        export_plan = [
            (app.name, app.export_fmt, app.export_ext)
            for app in selected
            if app.export_fmt and app.export_ext
        ]
        return mode, cli_apps, gui_apps, export_plan

    cli_apps = list(ARTCRAFT_APPS)
    if mode == "quick":
        gui_apps = [app for app in ARTCRAFT_APPS if app.quick_gui]
        export_plan = list(QUICK_EXPORTS)
    elif mode == "full":
        gui_apps = list(ARTCRAFT_APPS)
        export_plan = list(DEFAULT_EXPORTS)
    else:
        gui_apps = [app for app in ARTCRAFT_APPS if app.default_gui]
        export_plan = list(DEFAULT_EXPORTS)

    return mode, cli_apps, gui_apps, export_plan


def run_suite(args: argparse.Namespace) -> None:
    image_arg = args.image_positional if (args.image_positional and args.image == DEFAULT_IMAGE) else args.image
    image_path = Path(image_arg).resolve()
    if not image_path.is_file():
        raise SystemExit(f"ERROR: disk image not found: {image_path}")

    orig_stat = image_path.stat()
    mode, cli_apps, gui_apps, export_plan = select_apps(args)

    save_screenshots = args.output is not None
    temp_out_dir = None
    if args.output is not None:
        output_dir = Path(args.output).resolve()
        output_dir.mkdir(parents=True, exist_ok=True)
    else:
        temp_out_dir = tempfile.TemporaryDirectory(prefix="vibe-artcraft-out-")
        output_dir = Path(temp_out_dir.name)

    guest_opts = dict(
        memory=args.memory,
        qemu="qemu-system-x86_64",
        cpu="host" if args.accel == "kvm" else "max",
        extra_args=["-accel", args.accel, "-nic", "none"],
        save_screenshots=save_screenshots,
        accel=args.accel,
    )

    started = time.monotonic()
    reboot_verified = False

    try:
        # Always run against a private disposable copy; never touch --image.
        with tempfile.TemporaryDirectory(prefix="vibe-artcraft-") as work:
            disk = Path(work) / "vibeos.img"
            shutil.copyfile(image_path, disk)

            with ArtCraftVM(
                disk,
                output_dir,
                name=f"artcraft-{mode}",
                snapshot=False,
                **guest_opts,
            ) as vm:
                sizes = verify_inventory(vm)
                export_app_names = {app_name for app_name, _, _ in export_plan}
                cli_results, self_test_artifacts = probe_cli_modes(
                    vm, cli_apps, export_app_names, args.timeout
                )
                gui_results = verify_live_gui(vm, gui_apps, mode, args.timeout)
                exported = verify_exports(vm, export_plan, cli_results, self_test_artifacts, args.timeout)
                if mode == "full":
                    vm.shell("sync", "SYNCED", timeout=15.0)
                    vm.assert_no_fault("pre-reboot sync")

            if mode == "full" and exported:
                with ArtCraftVM(
                    disk,
                    output_dir,
                    name="artcraft-reboot",
                    snapshot=False,
                    **guest_opts,
                ) as vm:
                    verify_reboot_persistence(vm, exported)
                    reboot_verified = True

        # Sanity invariant: original image was never mutated.
        post_stat = image_path.stat()
        if post_stat.st_size != orig_stat.st_size or post_stat.st_mtime_ns != orig_stat.st_mtime_ns:
            raise AssertionError(f"Source disk image {image_path} changed unexpectedly!")

        elapsed = round(time.monotonic() - started, 1)
        summary = {
            "status": "PASS",
            "mode": mode,
            "image": str(image_path),
            "accel": args.accel,
            "memory_mib": args.memory,
            "elapsed_seconds": elapsed,
            "binaries_verified": len(sizes),
            "binary_sizes": sizes,
            "cli_checked": {
                k: {kk: vv for kk, vv in v.items() if kk != "help_text"}
                for k, v in cli_results.items()
            },
            "gui_checked": gui_results,
            "exports_verified": exported,
            "reboot_persistence_verified": reboot_verified,
        }
        if save_screenshots:
            (output_dir / "result.json").write_text(json.dumps(summary, indent=2) + "\n")

        out_note = f"; screenshots & evidence: {output_dir}" if save_screenshots else ""
        print(
            f"PASS ({mode}, {args.accel}, {elapsed}s): "
            f"{len(sizes)}/19 ELF64 binaries, {len(cli_results)} CLI checks, "
            f"{len(gui_results)} live GUI canvas launches, "
            f"{len(exported)} verified VibeFS exports"
            + (", cold-reboot persistence" if reboot_verified else "")
            + out_note
        )
    finally:
        if temp_out_dir is not None:
            temp_out_dir.cleanup()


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
        default=None,
        help="optional directory to save live PNG/PPM screenshots, serial logs, and result.json",
    )
    mode_group = parser.add_mutually_exclusive_group()
    mode_group.add_argument(
        "--quick",
        action="store_true",
        help="fast pass: all 19 binaries + CLI, 1 live GUI app per category (7), 5 core exports",
    )
    mode_group.add_argument(
        "--full",
        action="store_true",
        help="exhaustive pass: all 19 binaries live GUI + interactive click + all 7 exports + reboot",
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
        help=f"per-command timeout in seconds (default: {DEFAULT_TIMEOUT_S})",
    )
    parser.add_argument(
        "--apps",
        default=None,
        help="optional comma-separated subset of ArtCraft app names for targeted testing",
    )
    return parser


def main() -> None:
    args = build_parser().parse_args()
    run_suite(args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
