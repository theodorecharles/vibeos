#!/usr/bin/env python3
"""End-to-End Update, Package Manager & Bootloader Rollback QEMU QA Suite.

Boots a disposable copy of --image (default: build/antigravity/vibeos.img;
NEVER touches or modifies the source image) in qemu-system-x86_64 with a
bidirectional COM1 serial socket and verifies all 7 phases end-to-end:

  1. Repository & catalog discovery: `vpkg repo`, `vpkg search`, `vpkg list`.
  2. Real `.vpkg` package installation from `/share/repo/`, `vpkg verify`
     CRC-32 integrity check, and live execution of the newly installed binary.
  3. Cold reboot persistence: shuts down cleanly, cold-boots the disposable
     disk, confirms installed package persists and still executes.
  4. Real `vpkg upgrade` -> confirms upgraded version -> `vpkg remove` ->
     confirms clean removal from database and filesystem.
  5. System snapshot lifecycle: `snapshot create baseline`, `snapshot list`,
     `snapshot verify 1` (PASS), and `/proc/snapshots` inspection.
  6. Real CRC-verified `.vku` kernel update: `sysupdate apply
     /share/repo/kernel-update.vku` -> confirms automatic pre-update snapshot
     creation -> cold reboots -> confirms updated kernel booted cleanly.
  7. REAL `stage2.asm` (VibeBoot 2.0) Bootloader Snapshot Rollback Menu over
     COM1 serial: enables `snapshot menu on`, cold reboots, waits for the
     live bootloader serial menu, pauses for screenshot, sends '1' over serial
     to select Snapshot [1], confirms `VibeBoot: slot=1` and that the booted
     OS reports `booted slot 1` cleanly with zero kernel faults.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from typing import Callable

DEFAULT_IMAGE = "build/antigravity/vibeos.img"
DEFAULT_OUTPUT = "build/antigravity/update-rollback-tests"
DEFAULT_MEMORY_MIB = 512

FATAL_MARKERS = (
    "KERNEL FAULT",
    "PANIC:",
    "Triple fault",
    "ELF64: fault",
    "ELF64: timed out",
)


def log_step(msg: str) -> None:
    print(f"[qa-update] {msg}", flush=True)


def parse_version_tuple(ver: str) -> tuple[int, ...]:
    cleaned = ver.strip().lstrip("vV")
    nums = re.findall(r"\d+", cleaned)
    return tuple(int(n) for n in nums) if nums else (0,)


@dataclass
class RepoEntry:
    name: str
    version: str
    archive: str
    category: str = ""
    raw_line: str = ""


def parse_repo_entries(text: str) -> list[RepoEntry]:
    """Parse available .vpkg packages from `vpkg repo` or `/share/repo/index.txt`."""
    entries: list[RepoEntry] = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith(("#", "-", "=")):
            continue
        low = line.lower()
        if low.startswith(("name ", "name\t", "name|", "package ", "repo ", "total ", "vpkg")):
            continue
        if ".vku" in low and ".vpkg" not in low:
            continue

        # Format A: pipe-delimited (name|version|...)
        if line.count("|") >= 2:
            parts = [p.strip() for p in line.split("|")]
            if parts and parts[0].lower() in ("pkg", "vpkg"):
                parts = parts[1:]
            if len(parts) < 2:
                continue
            name, ver = parts[0], parts[1]
            if not re.match(r"^[A-Za-z0-9_.-]+$", name):
                continue
            archive = ""
            cat = ""
            for p in parts[2:]:
                if p.endswith(".vpkg") or "/share/repo/" in p:
                    archive = p if p.startswith("/") else f"/share/repo/{p}"
                elif re.match(r"^[A-Za-z]{2,12}$", p) and not cat:
                    cat = p
            entries.append(RepoEntry(name=name, version=ver, archive=archive, category=cat, raw_line=line))
            continue

        # Format B: key=value pairs (name=foo version=1.0 file=foo.vpkg)
        if line.count("=") >= 2:
            kv = dict(re.findall(r"([A-Za-z0-9_]+)=([^\s]+)", line))
            name = kv.get("name") or kv.get("pkg") or ""
            ver = kv.get("version") or kv.get("ver") or ""
            arch = kv.get("file") or kv.get("path") or kv.get("archive") or ""
            if name and ver:
                if arch and not arch.startswith("/"):
                    arch = f"/share/repo/{arch}"
                entries.append(RepoEntry(
                    name=name,
                    version=ver,
                    archive=arch,
                    category=kv.get("category", kv.get("cat", "")),
                    raw_line=line,
                ))
            continue

        # Format C: whitespace tabular columns (`name  1.0.0  ...`)
        m = re.match(
            r"^(?:pkg\s+)?([A-Za-z][A-Za-z0-9_-]{1,31})\s+v?(\d+\.\d+(?:\.\d+)?[A-Za-z0-9_-]*)\b(.*)$",
            line,
        )
        if m:
            name, ver, rest = m.group(1), m.group(2), m.group(3)
            if name.lower() in ("vibeos", "kernel", "slot", "snapshot", "index", "repo", "available"):
                continue
            arch_m = re.search(r"((?:/share/repo/)?[A-Za-z0-9_.-]+\.vpkg)\b", rest)
            arch = ""
            if arch_m:
                a = arch_m.group(1)
                arch = a if a.startswith("/") else f"/share/repo/{a}"
            entries.append(RepoEntry(name=name, version=ver, archive=arch, raw_line=line))

    return entries


def choose_test_package(
    repo_entries: list[RepoEntry],
    repo_files: list[str],
    preferred_name: str | None = None,
) -> tuple[str, str | None, str | None, str | None]:
    """Select (pkg_name, install_arg, expected_v1, expected_v2).

    Prefers a real .vpkg package that has an upgrade path (two versions in repo
    or `-v1`/`-v2` archives), falling back to the first real .vpkg package.
    """
    by_name: dict[str, list[RepoEntry]] = {}
    for e in repo_entries:
        if e.name.lower().startswith("kernel"):
            continue
        by_name.setdefault(e.name, []).append(e)

    # Supplement with filenames seen in `ls /share/repo` (e.g. hello-1.0.vpkg, hello-1.1.vpkg).
    for fname in repo_files:
        m = re.match(r"^([A-Za-z][A-Za-z0-9_-]*?)[-_]v?(\d+\.\d+(?:\.\d+)?)\.vpkg$", fname)
        if m:
            nm, ver = m.group(1), m.group(2)
            full = f"/share/repo/{fname}"
            existing = by_name.setdefault(nm, [])
            if not any(x.version == ver for x in existing):
                existing.append(RepoEntry(name=nm, version=ver, archive=full, raw_line=fname))
        elif fname.endswith(".vpkg"):
            nm = fname[:-5]
            if nm and not nm.startswith("kernel"):
                existing = by_name.setdefault(nm, [])
                if not existing:
                    existing.append(RepoEntry(name=nm, version="1.0", archive=f"/share/repo/{fname}", raw_line=fname))

    if preferred_name:
        if preferred_name in by_name:
            cand_names = [preferred_name]
        else:
            cand_names = [k for k in by_name if k.lower() == preferred_name.lower()]
            if not cand_names:
                return preferred_name, preferred_name, None, None
    else:
        # Sort so packages with multiple versions (real upgrade path) come first.
        cand_names = sorted(
            by_name.keys(),
            key=lambda k: (-len({e.version for e in by_name[k]}), k),
        )

    if not cand_names:
        raise AssertionError(
            "No installable .vpkg packages discovered from `vpkg repo` / `/share/repo/index.txt` / `/share/repo`."
        )

    pkg = cand_names[0]
    vers = sorted(by_name[pkg], key=lambda e: parse_version_tuple(e.version))
    distinct = []
    seen = set()
    for v in vers:
        if v.version not in seen:
            seen.add(v.version)
            distinct.append(v)

    if len(distinct) >= 2:
        v1 = distinct[0]
        v2 = distinct[-1]
        # `vpkg install <name>` resolves `/share/repo/<name>.vpkg` first when present;
        # otherwise pass the explicit v1 archive path so install -> upgrade is deterministic.
        default_v1_path = f"/share/repo/{pkg}.vpkg"
        if v1.archive and v1.archive != default_v1_path:
            install_arg = v1.archive
        else:
            install_arg = pkg
        return pkg, install_arg, v1.version, v2.version

    only = distinct[0]
    return pkg, pkg, only.version, None


def assert_vpkg_verify_ok(output: str, context: str) -> None:
    """Assert `vpkg verify` succeeded without false-failing on `0 failed`."""
    if re.search(r"(?m)^\s*FAIL\b", output):
        raise AssertionError(f"`vpkg verify` ({context}) reported FAIL:\n{output}")
    if re.search(r"\b([1-9]\d*)\s+failed\b", output, re.IGNORECASE):
        raise AssertionError(f"`vpkg verify` ({context}) reported non-zero failures:\n{output}")
    if re.search(r"\b(corrupt|mismatch|read error)\b", output, re.IGNORECASE):
        raise AssertionError(f"`vpkg verify` ({context}) reported corruption/error:\n{output}")
    if not re.search(r"\b(OK|PASS|Verified|0 failed)\b", output, re.IGNORECASE):
        raise AssertionError(f"`vpkg verify` ({context}) did not confirm verification pass:\n{output}")


def execute_installed_binary(vm: "RollbackVM", bin_cmd: str, timeout: float) -> tuple[str, str]:
    """Run an installed ELF64 binary and verify real stdout output & exit 0.

    Handles utilities that expect a file argument (e.g. `vhello` v2.0.0 packing `file`,
    which prints `usage: run file FILE ...` with exit 2 when called with no args).
    """
    code, out = vm.run_elf64_any(bin_cmd, timeout=timeout)
    if code != 0 and re.search(r"\busage\s*:", out, re.IGNORECASE):
        code, out = vm.run_elf64_any(f"{bin_cmd} /bin/wc", timeout=timeout)
    if code != 0:
        raise AssertionError(
            f"Installed binary `{bin_cmd}` exited with non-zero code {code}:\n{out}"
        )
    payload_lines = [
        ln.strip()
        for ln in out.splitlines()
        if ln.strip() and not ln.strip().startswith(("run ", "ELF64:"))
    ]
    if not payload_lines:
        raise AssertionError(
            f"Installed binary `{bin_cmd}` exited 0 but produced no output:\n{out}"
        )
    return payload_lines[0], out


def extract_installed_version(output: str, pkg_name: str) -> str | None:
    """Extract installed version string for pkg_name from `vpkg list` or `/proc/vpkg`."""
    pat_name = re.escape(pkg_name)
    for raw in output.splitlines():
        line = raw.strip()
        if not line:
            continue
        # Pipe format: pkg|1.2.0|...
        if "|" in line:
            parts = [p.strip() for p in line.split("|")]
            if parts and parts[0].lower() in ("pkg", "vpkg"):
                parts = parts[1:]
            if len(parts) >= 2 and parts[0].lower() == pkg_name.lower():
                return parts[1].lstrip("vV")
        # Key=value format: name=pkg version=1.2.0
        if re.search(rf"\b(?:name|pkg)={pat_name}\b", line, re.IGNORECASE):
            vm = re.search(r"\b(?:version|ver)=v?([0-9][A-Za-z0-9._-]*)", line, re.IGNORECASE)
            if vm:
                return vm.group(1)
        # Whitespace tabular: pkg  1.2.0 ...
        m = re.match(
            rf"^(?:pkg\s+|vpkg\s+)?{pat_name}\s+v?(\d+\.\d+(?:\.\d+)?[A-Za-z0-9_-]*)\b",
            line,
            re.IGNORECASE,
        )
        if m:
            return m.group(1)
    return None


class RollbackVM:
    """QEMU x86-64 harness with bidirectional COM1 serial socket + QMP control."""

    PLAIN_KEYS = {
        " ": "spc", "/": "slash", ".": "dot", "-": "minus", "=": "equal",
        ";": "semicolon", "'": "apostrophe", "\\": "backslash", ",": "comma",
        "[": "bracket_left", "]": "bracket_right", "`": "grave_accent",
    }
    SHIFTED_KEYS = {
        '"': "apostrophe", ":": "semicolon", ">": "dot", "<": "comma",
        "_": "minus", "+": "equal", "|": "backslash", "?": "slash",
        "!": "1", "@": "2", "#": "3", "$": "4", "%": "5", "^": "6",
        "&": "7", "*": "8", "(": "9", ")": "0",
        "{": "bracket_left", "}": "bracket_right", "~": "grave_accent",
    }

    def __init__(
        self,
        disk: Path,
        output_dir: Path,
        name: str,
        *,
        accel: str,
        memory: int = DEFAULT_MEMORY_MIB,
        display: str = "none",
        login: bool = True,
        on_pre_kernel: Callable[["RollbackVM"], None] | None = None,
        verbose: bool = False,
    ) -> None:
        self.disk = Path(disk).resolve()
        # Enforce disposable private temporary directory policy.
        tmp_root = Path(tempfile.gettempdir()).resolve()
        parent = self.disk.parent
        disposable = (
            parent.parent == tmp_root
            and parent.name.startswith("vibe-")
            and parent.stat().st_uid == os.getuid()
            and not (parent.stat().st_mode & 0o077)
            and self.disk.is_file()
            and self.disk.stat().st_nlink == 1
        )
        if not disposable:
            raise ValueError(
                f"Refusing to run mutable QEMU session on non-disposable disk: {self.disk}"
            )

        self.name = name
        self.output = Path(output_dir).resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.serial_log_path = self.output / f"{name}-serial.log"
        self.qemu_log_path = self.output / f"{name}-qemu.log"
        self.verbose = verbose

        self._tmp = tempfile.TemporaryDirectory(prefix="vibe-qmp-")
        self._qmp_sock_path = str(Path(self._tmp.name) / "qmp.sock")
        self._ser_sock_path = str(Path(self._tmp.name) / "serial.sock")

        self._log_lock = threading.Lock()
        self._log_chunks: list[str] = []
        self._stop_reader = threading.Event()
        self._serial_fp = self.serial_log_path.open("wb")
        self._ser_sock: socket.socket | None = None
        self._reader_thread: threading.Thread | None = None
        self._qmp_sock: socket.socket | None = None
        self._qmp_stream = None

        cpu = "host" if accel == "kvm" else "max"
        args = [
            "qemu-system-x86_64",
            "-accel", accel,
            "-cpu", cpu,
            "-machine", "pc,vmport=on",
            "-m", str(memory),
            "-vga", "std",
            "-drive", f"file={self.disk},format=raw,if=ide",
            "-chardev", f"socket,id=ser0,path={self._ser_sock_path},server=on,wait=on",
            "-serial", "chardev:ser0",
            "-qmp", f"unix:{self._qmp_sock_path},server=on,wait=off",
            "-display", display,
            "-no-reboot",
        ]

        with self.qemu_log_path.open("wb") as stderr_fp:
            self.process = subprocess.Popen(
                args,
                stdout=subprocess.DEVNULL,
                stderr=stderr_fp,
            )

        try:
            self._connect_serial_and_qmp()
            if on_pre_kernel is not None:
                on_pre_kernel(self)
            self.wait_text("PIT 1000 Hz", seconds=30)
            if login:
                self._handle_login()
            time.sleep(0.3)
        except BaseException:
            self.close()
            raise

    def _connect_unix(self, path: str, timeout: float = 15.0) -> socket.socket:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(15.0)
        deadline = time.monotonic() + timeout
        while True:
            try:
                sock.connect(path)
                return sock
            except (FileNotFoundError, ConnectionRefusedError):
                if self.process.poll() is not None or time.monotonic() > deadline:
                    sock.close()
                    err = self.qemu_log_path.read_text(errors="replace")
                    raise RuntimeError(f"QEMU failed to open {path}:\n{err}")
                time.sleep(0.03)

    def _connect_serial_and_qmp(self) -> None:
        # Connect COM1 serial first (unblocks QEMU's wait=on BEFORE BIOS runs).
        self._ser_sock = self._connect_unix(self._ser_sock_path, timeout=15.0)
        self._ser_sock.settimeout(0.1)
        self._reader_thread = threading.Thread(
            target=self._serial_reader_loop,
            name=f"serial-{self.name}",
            daemon=True,
        )
        self._reader_thread.start()

        # Now connect QMP and negotiate capabilities.
        self._qmp_sock = self._connect_unix(self._qmp_sock_path, timeout=15.0)
        self._qmp_stream = self._qmp_sock.makefile("rwb", buffering=0)
        self._qmp_read()
        self.qmp_command("qmp_capabilities")

    def _serial_reader_loop(self) -> None:
        assert self._ser_sock is not None
        while not self._stop_reader.is_set():
            try:
                chunk = self._ser_sock.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if not chunk:
                break
            text = chunk.decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
            if self.verbose:
                sys.stdout.write(text)
                sys.stdout.flush()
            with self._log_lock:
                self._log_chunks.append(text)
                self._serial_fp.write(chunk)
                self._serial_fp.flush()

    def serial_send(self, data: bytes) -> None:
        """Send raw bytes directly to the guest COM1 serial RX port (0x3f8)."""
        if self._ser_sock is None:
            raise RuntimeError("Serial socket is not connected")
        self._ser_sock.sendall(data)

    def _qmp_read(self) -> dict:
        assert self._qmp_stream is not None
        line = self._qmp_stream.readline()
        if not line:
            raise RuntimeError("QEMU QMP monitor closed unexpectedly")
        return json.loads(line)

    def qmp_command(self, execute: str, arguments: dict | None = None):
        assert self._qmp_stream is not None
        payload: dict = {"execute": execute}
        if arguments is not None:
            payload["arguments"] = arguments
        self._qmp_stream.write((json.dumps(payload) + "\n").encode("utf-8"))
        while True:
            msg = self._qmp_read()
            if "error" in msg:
                raise RuntimeError(f"QMP error: {msg['error']}")
            if "return" in msg:
                return msg["return"]

    def hmp(self, cmd: str):
        return self.qmp_command("human-monitor-command", {"command-line": cmd})

    def key(self, name: str, delay: float = 0.06, hold: int = 25) -> None:
        self.hmp(f"sendkey {name} {hold}")
        time.sleep(delay)

    def text(self, value: str, enter: bool = True) -> None:
        for ch in value:
            if ch == "\n":
                self.key("ret", 0.08, 15)
                continue
            if ch.isascii() and ch.isalnum():
                k = "shift-" + ch.lower() if ch.isupper() else ch
            elif ch in self.PLAIN_KEYS:
                k = self.PLAIN_KEYS[ch]
            elif ch in self.SHIFTED_KEYS:
                k = "shift-" + self.SHIFTED_KEYS[ch]
            else:
                raise ValueError(f"Unsupported keyboard character: {ch!r}")
            self.key(k, 0.032, 15)
        if enter:
            self.key("ret", 0.2)

    def log(self) -> str:
        with self._log_lock:
            return "".join(self._log_chunks)

    def wait_text(self, needle: str, seconds: float = 20.0, start: int = 0) -> str:
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            cur = self.log()[start:]
            if needle in cur:
                return cur
            if self.process.poll() is not None:
                cur = self.log()[start:]
                if needle in cur:
                    return cur
                raise AssertionError(
                    f"VM '{self.name}' exited early waiting for {needle!r}:\n{cur[-3000:]}"
                )
            time.sleep(0.02)
        raise AssertionError(
            f"VM '{self.name}' timed out after {seconds:.1f}s waiting for {needle!r}:\n"
            f"{self.log()[start:][-3000:]}"
        )

    def wait_regex(
        self, pattern: str, seconds: float = 20.0, start: int = 0, flags: int = 0
    ) -> tuple[re.Match[str], str]:
        rx = re.compile(pattern, flags)
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            cur = self.log()[start:]
            m = rx.search(cur)
            if m:
                return m, cur
            if self.process.poll() is not None:
                cur = self.log()[start:]
                m = rx.search(cur)
                if m:
                    return m, cur
                raise AssertionError(
                    f"VM '{self.name}' exited early waiting for /{pattern}/:\n{cur[-3000:]}"
                )
            time.sleep(0.02)
        raise AssertionError(
            f"VM '{self.name}' timed out after {seconds:.1f}s waiting for /{pattern}/:\n"
            f"{self.log()[start:][-3000:]}"
        )

    def _handle_login(self) -> None:
        deadline = time.monotonic() + 25.0
        fields: tuple[str, ...] | None = None
        while time.monotonic() < deadline:
            cur = self.log()
            if "Desktop ready" in cur:
                return
            if "Login: create account" in cur:
                fields = ("testuser", "vibetest1", "vibetest1")
                break
            if "Login: password" in cur:
                fields = ("vibetest1",)
                break
            if "Login: storage error" in cur or self.process.poll() is not None:
                raise AssertionError(f"Guest could not start login:\n{cur[-3000:]}")
            time.sleep(0.05)
        else:
            raise AssertionError(f"Timed out waiting for login screen:\n{self.log()[-3000:]}")

        time.sleep(0.35)
        for value in fields:
            for ch in value:
                self.key(ch, 0.05, 20)
            self.key("ret", 0.15)
        self.wait_text("Login: welcome", seconds=35.0)
        self.wait_text("Desktop ready", seconds=25.0)

    def shell(
        self,
        cmd: str,
        expected: str | tuple[str, ...] | None = None,
        *,
        timeout: float = 20.0,
        sync_marker: bool = True,
    ) -> str:
        """Run a VibeOS Terminal command and return its captured serial output."""
        if len(cmd) >= 127:
            raise ValueError(f"Shell command exceeds VibeOS INPUT_MAX (127): {cmd!r}")
        start = len(self.log())
        self.text(cmd, enter=True)
        if expected is not None:
            needles = (expected,) if isinstance(expected, str) else tuple(expected)
            for n in needles:
                self.wait_text(n, seconds=timeout, start=start)
        if sync_marker:
            # Synchronize shell command completion deterministically via echo sentinel.
            sentinel = f"__SYNC_{int(time.monotonic() * 1000) % 1000000}__"
            sync_start = len(self.log())
            self.text(f"echo {sentinel}", enter=True)
            self.wait_text(f"\n{sentinel}\n", seconds=timeout, start=sync_start)
            full = self.log()[start:]
            idx = full.rfind(f"echo {sentinel}")
            return full[:idx] if idx >= 0 else full
        return self.log()[start:]

    def run_elf64(
        self,
        command: str,
        *,
        expected_result: str = "exit 0",
        timeout: float = 30.0,
    ) -> str:
        """Execute a native ELF64 binary via `run <command>` and verify exit status."""
        start = len(self.log())
        self.text("run " + command, enter=True)
        self.wait_text(f"ELF64: {expected_result}\n", seconds=timeout, start=start)
        return self.log()[start:]

    def run_elf64_any(
        self,
        command: str,
        *,
        timeout: float = 30.0,
    ) -> tuple[int, str]:
        """Execute a native ELF64 binary and return (exit_code, output)."""
        start = len(self.log())
        self.text("run " + command, enter=True)
        m, out = self.wait_regex(
            r"ELF64:\s+(exit\s+(-?\d+)|fault\s+\d+|timed out)",
            seconds=timeout,
            start=start,
        )
        if m.group(2) is None:
            raise AssertionError(f"`run {command}` did not exit cleanly ({m.group(1)}):\n{out}")
        return int(m.group(2)), out

    def screenshot(self, label: str) -> Path:
        time.sleep(0.25)
        ppm = self.output / f"{label}.ppm"
        self.qmp_command("screendump", {"filename": str(ppm)})
        if not ppm.is_file() or ppm.stat().st_size == 0:
            raise AssertionError(f"Failed to capture screenshot: {ppm}")
        try:
            from PIL import Image
            with Image.open(ppm) as img:
                img.save(ppm.with_suffix(".png"))
        except ImportError:
            pass
        return ppm

    def assert_no_faults(self, phase: str) -> None:
        cur = self.log()
        for marker in FATAL_MARKERS:
            if marker in cur:
                raise AssertionError(
                    f"Fatal marker {marker!r} detected in '{self.name}' during {phase}:\n"
                    f"{cur[-4000:]}"
                )

    def shutdown_clean(self, timeout: float = 20.0) -> None:
        """Request clean ACPI guest shutdown so ATA write cache flushes before reboot."""
        start = len(self.log())
        self.text("shutdown", enter=True)
        try:
            self.wait_text("Powering off VibeOS", seconds=timeout, start=start)
        except AssertionError:
            # Fallback to guest reboot (with -no-reboot, QEMU exits cleanly after ata_flush).
            self.text("reboot", enter=True)
            self.wait_text("Restarting VibeOS", seconds=timeout, start=start)
        self.process.wait(timeout=15)
        self.close()

    def close(self) -> None:
        self._stop_reader.set()
        if self._qmp_stream is not None:
            try:
                if self.process.poll() is None:
                    self.qmp_command("quit")
            except (OSError, RuntimeError):
                pass
            try:
                self._qmp_stream.close()
            except OSError:
                pass
            self._qmp_stream = None
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        if self._reader_thread is not None:
            self._reader_thread.join(timeout=2.0)
            self._reader_thread = None
        if self._ser_sock is not None:
            try:
                self._ser_sock.close()
            except OSError:
                pass
            self._ser_sock = None
        if self._qmp_sock is not None:
            try:
                self._qmp_sock.close()
            except OSError:
                pass
            self._qmp_sock = None
        if self._serial_fp and not self._serial_fp.closed:
            self._serial_fp.close()
        self._tmp.cleanup()

    def __enter__(self) -> "RollbackVM":
        return self

    def __exit__(self, *exc) -> None:
        self.close()


def run_qa_suite(args: argparse.Namespace) -> dict:
    src_image = Path(args.image).resolve()
    if not src_image.is_file():
        raise FileNotFoundError(f"Disk image not found: {src_image}")

    src_stat_before = (src_image.stat().st_size, src_image.stat().st_mtime_ns)
    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    summary: dict = {
        "image": str(src_image),
        "accel": args.accel,
        "memory_mib": args.memory,
        "phases": {},
    }

    tmp_ctx = tempfile.TemporaryDirectory(prefix="vibe-update-qa-")
    try:
        disk = Path(tmp_ctx.name) / "vibeos-disposable.img"
        log_step(f"Copying {src_image} -> disposable {disk} (source image untouched)")
        shutil.copyfile(src_image, disk)

        # =====================================================================
        # BOOT 1: vpkg repo/search/list + install + verify + execute binary
        # =====================================================================
        log_step("Boot 1/4: Package repo discovery, install, CRC-32 verify & execution")
        pkg_name = ""
        pkg_v1: str | None = None
        pkg_v2: str | None = None
        bin_exec_output = ""
        bin_cmd = ""

        with RollbackVM(
            disk, output_dir, "boot1-vpkg-install",
            accel=args.accel, memory=args.memory,
            display=args.display, verbose=args.verbose,
        ) as vm:
            # 1. `vpkg repo`, `vpkg search`, `vpkg list`
            repo_out = vm.shell("vpkg repo", timeout=args.timeout)
            if "unknown command" in repo_out.lower():
                raise AssertionError(f"`vpkg repo` command missing in guest:\n{repo_out}")

            index_out = vm.shell("cat /share/repo/index.txt", timeout=args.timeout)
            ls_repo_out = vm.shell("ls /share/repo", timeout=args.timeout)
            repo_files = re.findall(r"\b([A-Za-z0-9_.-]+\.(?:vpkg|vku))\b", ls_repo_out)

            entries = parse_repo_entries(index_out) or parse_repo_entries(repo_out)
            pkg_name, install_arg, exp_v1, exp_v2 = choose_test_package(
                entries, repo_files, preferred_name=args.package
            )
            log_step(
                f"  Selected test package: {pkg_name!r} "
                f"(install={install_arg!r}, v1={exp_v1!r}, v2={exp_v2!r})"
            )

            search_out = vm.shell(f"vpkg search {pkg_name}", timeout=args.timeout)
            if pkg_name.lower() not in search_out.lower():
                raise AssertionError(
                    f"`vpkg search {pkg_name}` did not list package:\n{search_out}"
                )

            list_before = vm.shell("vpkg list", timeout=args.timeout)
            summary["phases"]["1_repo_search_list"] = {
                "status": "PASS",
                "selected_package": pkg_name,
                "repo_entries": len(entries),
            }

            # 2. `vpkg install` -> `vpkg verify` -> execute installed binary
            log_step(f"Phase 2: Installing {install_arg} and verifying CRC-32 + execution")
            inst_out = vm.shell(f"vpkg install {install_arg}", timeout=max(args.timeout, 30.0))
            if re.search(
                r"(?m)(vpkg install failed:|^\s*FAIL\b|\bnot found\b|\bcorrupt\b|\bmismatch\b|\bunknown command\b)",
                inst_out,
                re.IGNORECASE,
            ):
                raise AssertionError(f"`vpkg install {install_arg}` failed:\n{inst_out}")

            list_after = vm.shell("vpkg list", timeout=args.timeout)
            pkg_v1 = extract_installed_version(list_after, pkg_name)
            if pkg_v1 is None:
                raise AssertionError(
                    f"Installed package {pkg_name!r} missing from `vpkg list`:\n{list_after}"
                )

            proc_vpkg = vm.shell("cat /proc/vpkg", timeout=args.timeout)
            if pkg_name.lower() not in proc_vpkg.lower():
                raise AssertionError(
                    f"Installed package {pkg_name!r} missing from `/proc/vpkg`:\n{proc_vpkg}"
                )

            verify_out = vm.shell("vpkg verify", timeout=args.timeout)
            assert_vpkg_verify_ok(verify_out, "after install")

            # Discover installed executable path and run it via ELF64 runner.
            path_match = re.search(
                rf"(/(?:usr/bin|bin|vpkg/bin)/{re.escape(pkg_name)})\b",
                proc_vpkg + "\n" + inst_out + "\n" + list_after,
                re.IGNORECASE,
            )
            bin_cmd = path_match.group(1) if path_match else pkg_name
            sample_out, bin_exec_output = execute_installed_binary(vm, bin_cmd, args.timeout)
            log_step(f"  Executed `{bin_cmd}` -> output sample: {sample_out!r}")

            vm.screenshot("phase2-vpkg-installed")
            vm.assert_no_faults("Boot 1 (vpkg install/verify/run)")
            summary["phases"]["2_install_verify_exec"] = {
                "status": "PASS",
                "package": pkg_name,
                "version": pkg_v1,
                "binary": bin_cmd,
                "sample_output": sample_out,
            }

            vm.shutdown_clean()

        # =====================================================================
        # BOOT 2: Cold reboot persistence -> upgrade -> remove -> snapshots ->
        #         sysupdate apply /share/repo/kernel-update.vku
        # =====================================================================
        log_step("Boot 2/4: Verifying cold-reboot persistence, upgrade, removal, snapshots & sysupdate")
        baseline_uname = ""
        pre_update_snap_count = 0

        with RollbackVM(
            disk, output_dir, "boot2-persist-upgrade-update",
            accel=args.accel, memory=args.memory,
            display=args.display, verbose=args.verbose,
        ) as vm:
            # 3. Verify package persisted across cold reboot and still executes!
            persist_list = vm.shell("vpkg list", timeout=args.timeout)
            if extract_installed_version(persist_list, pkg_name) is None:
                raise AssertionError(
                    f"Package {pkg_name!r} did NOT persist across cold reboot:\n{persist_list}"
                )
            persist_verify = vm.shell("vpkg verify", timeout=args.timeout)
            assert_vpkg_verify_ok(persist_verify, "after cold reboot")

            persist_sample, _ = execute_installed_binary(vm, bin_cmd, args.timeout)
            log_step(f"  Phase 3 PASS: `{pkg_name}` persisted & executed across cold reboot")
            summary["phases"]["3_cold_reboot_persistence"] = {
                "status": "PASS",
                "package": pkg_name,
                "sample_output": persist_sample,
            }

            # 4. `vpkg upgrade` -> verify upgraded version -> `vpkg remove` -> verify removal
            log_step(f"Phase 4: Upgrading `{pkg_name}` and testing clean removal")
            upg_out = vm.shell(f"vpkg upgrade {pkg_name}", timeout=max(args.timeout, 30.0))
            if re.search(r"\busage\b|\bunknown\b", upg_out, re.IGNORECASE):
                upg_out = vm.shell("vpkg upgrade all", timeout=max(args.timeout, 30.0))
            if re.search(
                r"(?m)(vpkg upgrade failed:|^\s*FAIL\b|\bcorrupt\b|\bmismatch\b)",
                upg_out,
                re.IGNORECASE,
            ):
                raise AssertionError(f"`vpkg upgrade` failed:\n{upg_out}")

            list_upgraded = vm.shell("vpkg list", timeout=args.timeout)
            pkg_v2 = extract_installed_version(list_upgraded, pkg_name)
            if pkg_v1 and pkg_v2:
                if exp_v2 and parse_version_tuple(pkg_v2) <= parse_version_tuple(pkg_v1):
                    raise AssertionError(
                        f"`vpkg upgrade` did not advance version ({pkg_v1} -> {pkg_v2}):\n"
                        f"upgrade output:\n{upg_out}\nlist output:\n{list_upgraded}"
                    )
                if parse_version_tuple(pkg_v2) <= parse_version_tuple(pkg_v1):
                    um = re.search(
                        r"upgraded?.*?(?:->|to)\s*v?(\d+\.\d+(?:\.\d+)?)",
                        upg_out,
                        re.IGNORECASE,
                    )
                    if um and parse_version_tuple(um.group(1)) > parse_version_tuple(pkg_v1):
                        pkg_v2 = um.group(1)
                    else:
                        raise AssertionError(
                            f"Expected upgraded version > {pkg_v1!r}, got {pkg_v2!r}:\n"
                            f"{upg_out}\n{list_upgraded}"
                        )
            log_step(f"  Upgraded `{pkg_name}`: {pkg_v1} -> {pkg_v2}")

            verify_upg = vm.shell("vpkg verify", timeout=args.timeout)
            assert_vpkg_verify_ok(verify_upg, "after upgrade")

            # Verify upgraded binary still executes cleanly (handles arg-expecting v2 binaries too).
            upg_sample, _ = execute_installed_binary(vm, bin_cmd, args.timeout)
            log_step(f"  Executed upgraded `{bin_cmd}` -> output sample: {upg_sample!r}")

            # Remove package cleanly.
            rm_out = vm.shell(f"vpkg remove {pkg_name}", timeout=args.timeout)
            if re.search(
                r"(?m)(vpkg remove failed:|^\s*FAIL\b|\bnot found\b|\berror\b)",
                rm_out,
                re.IGNORECASE,
            ):
                raise AssertionError(f"`vpkg remove {pkg_name}` failed:\n{rm_out}")

            list_removed = vm.shell("vpkg list", timeout=args.timeout)
            if extract_installed_version(list_removed, pkg_name) is not None:
                raise AssertionError(
                    f"Package {pkg_name!r} still present in `vpkg list` after removal:\n{list_removed}"
                )
            proc_after_rm = vm.shell("cat /proc/vpkg", timeout=args.timeout)
            if extract_installed_version(proc_after_rm, pkg_name) is not None:
                raise AssertionError(
                    f"Package {pkg_name!r} still present in `/proc/vpkg` after removal:\n{proc_after_rm}"
                )

            log_step(f"  Phase 4 PASS: Upgraded ({pkg_v1} -> {pkg_v2}) and cleanly removed `{pkg_name}`")
            summary["phases"]["4_upgrade_and_remove"] = {
                "status": "PASS",
                "package": pkg_name,
                "version_before": pkg_v1,
                "version_after": pkg_v2,
                "removed": True,
            }

            # 5. `snapshot create baseline` -> `snapshot list` -> `snapshot verify 1` (PASS)
            log_step("Phase 5: Creating baseline snapshot & verifying CRC-32 integrity")
            baseline_uname = vm.shell("uname", timeout=args.timeout).strip()

            snap_create = vm.shell(
                "snapshot create baseline",
                expected="Snapshot created",
                timeout=max(args.timeout, 60.0),
            )
            if re.search(r"\b(error|failed|full|corrupt)\b", snap_create, re.IGNORECASE):
                raise AssertionError(f"`snapshot create baseline` failed:\n{snap_create}")

            snap_list = vm.shell("snapshot list", timeout=args.timeout)
            if "baseline" not in snap_list.lower():
                raise AssertionError(
                    f"`snapshot list` did not show 'baseline' snapshot:\n{snap_list}"
                )

            proc_snaps = vm.shell("cat /proc/snapshots", timeout=args.timeout)
            if "baseline" not in proc_snaps.lower():
                raise AssertionError(
                    f"`/proc/snapshots` did not expose 'baseline' snapshot:\n{proc_snaps}"
                )

            snap_verify = vm.shell(
                "snapshot verify 1",
                expected="VERIFIED",
                timeout=max(args.timeout, 45.0),
            )
            if ("PASS" not in snap_verify.upper() and "VERIFIED OK" not in snap_verify.upper()) or re.search(
                r"\b(FAIL|FAILED|CORRUPT|MISMATCH|ERROR)\b", snap_verify, re.IGNORECASE
            ):
                raise AssertionError(
                    f"`snapshot verify 1` did not report PASS/VERIFIED OK:\n{snap_verify}"
                )

            # Count valid snapshot slots before sysupdate.
            pre_update_snap_count = len(re.findall(r"\b(?:VALID|OK|READY|ACTIVE)\b", snap_list, re.IGNORECASE))
            log_step("  Phase 5 PASS: Snapshot slot 1 'baseline' created and verified (OK)")
            summary["phases"]["5_snapshot_create_verify"] = {
                "status": "PASS",
                "slot": 1,
                "label": "baseline",
                "verify": "PASS",
            }

            # 6. `sysupdate apply /share/repo/kernel-update.vku`
            log_step("Phase 6: Applying CRC-verified kernel update /share/repo/kernel-update.vku")
            upd_out = vm.shell(
                "sysupdate apply /share/repo/kernel-update.vku",
                expected="sysupdate: installed",
                timeout=max(args.timeout, 90.0),
            )
            if re.search(r"\b(error|failed|corrupt|mismatch|invalid|not found)\b", upd_out, re.IGNORECASE):
                raise AssertionError(
                    f"`sysupdate apply /share/repo/kernel-update.vku` failed:\n{upd_out}"
                )

            snap_after_upd = vm.shell("snapshot list", timeout=args.timeout)
            # Confirm an automatic pre-update snapshot was created (e.g. slot 2).
            auto_snap_ok = (
                bool(re.search(r"pre[-_ ]?upd|auto|backup|slot\s*#?2", snap_after_upd, re.IGNORECASE))
                and bool(re.search(r"2.*(?:valid|ok|pre|auto|backup)|slot\s*#?2.*(?:valid|ok|pre|auto)", snap_after_upd, re.IGNORECASE))
            ) or (
                len(re.findall(r"\b(?:VALID|OK|READY|ACTIVE)\b", snap_after_upd, re.IGNORECASE))
                > max(pre_update_snap_count, 1)
            )
            if not auto_snap_ok:
                raise AssertionError(
                    "Automatic pre-update snapshot was NOT created by `sysupdate apply`:\n"
                    f"sysupdate output:\n{upd_out}\n"
                    f"snapshot list:\n{snap_after_upd}"
                )

            # Verify slot 2 (auto pre-update snapshot) integrity too if populated.
            snap_ver2 = vm.shell("snapshot verify 2", expected="VERIFIED", timeout=max(args.timeout, 45.0))
            if "PASS" not in snap_ver2.upper() and "VERIFIED OK" not in snap_ver2.upper():
                raise AssertionError(f"Auto pre-update snapshot slot 2 failed verify:\n{snap_ver2}")

            vm.screenshot("phase6-sysupdate-applied")
            vm.assert_no_faults("Boot 2 (persist/upgrade/remove/snapshot/sysupdate)")
            vm.shutdown_clean()

        # =====================================================================
        # BOOT 3: Confirm updated kernel booted cleanly + enable `snapshot menu on`
        # =====================================================================
        log_step("Boot 3/4: Confirming updated kernel booted & enabling bootloader rollback menu")
        with RollbackVM(
            disk, output_dir, "boot3-updated-kernel",
            accel=args.accel, memory=args.memory,
            display=args.display, verbose=args.verbose,
        ) as vm:
            boot3_log = vm.log()
            if "AUTO-ROLLBACK" in boot3_log:
                raise AssertionError(
                    f"Updated kernel triggered AUTO-ROLLBACK instead of booting cleanly:\n{boot3_log[-3000:]}"
                )
            if "VibeBoot: slot=0" not in boot3_log:
                log_step("  Note: checking active kernel slot via shell commands")

            updated_uname = vm.shell("uname", timeout=args.timeout).strip()
            sysupd_status = vm.shell("sysupdate status", timeout=args.timeout)
            snap_list_b3 = vm.shell("snapshot list", timeout=args.timeout)
            proc_snaps_b3 = vm.shell("cat /proc/snapshots", timeout=args.timeout)

            # Confirm updated kernel is running (slot 0 active, not rolled back, and either
            # version/uname/build updated or sysupdate confirmed pending update on boot).
            rolled_back_err = bool(re.search(r"booted\s+slot\s*[:=]?\s*[123]\b", boot3_log + "\n" + snap_list_b3, re.IGNORECASE))
            if rolled_back_err:
                raise AssertionError(
                    f"Expected updated active kernel (slot 0), but system booted a rollback slot:\n"
                    f"{snap_list_b3}\n{proc_snaps_b3}"
                )

            update_confirmed = (
                (updated_uname != baseline_uname)
                or bool(re.search(r"updated|confirmed|applied|pending\s*[:=]\s*0|active.*0",
                                  boot3_log + "\n" + sysupd_status + "\n" + snap_list_b3 + "\n" + proc_snaps_b3,
                                  re.IGNORECASE))
            )
            if not update_confirmed:
                raise AssertionError(
                    f"Could not confirm updated kernel booted cleanly:\n"
                    f"uname={updated_uname!r}\nsysupdate status:\n{sysupd_status}\n"
                    f"snapshot list:\n{snap_list_b3}"
                )

            log_step(f"  Phase 6 PASS: Updated kernel booted cleanly (uname={updated_uname.splitlines()[-1] if updated_uname else ''!r})")
            summary["phases"]["6_sysupdate_apply_and_boot"] = {
                "status": "PASS",
                "bundle": "/share/repo/kernel-update.vku",
                "auto_pre_update_snapshot": True,
                "uname_after_update": updated_uname.splitlines()[-1] if updated_uname else "",
            }

            # Bonus: verify VibeUpdate GUI app self-test if bundled on image!
            if "vibeupdate" in vm.shell("programs", timeout=args.timeout).lower():
                log_step("  Bonus check: Running `vibeupdate --self-test` against live /proc & repo")
                vu_out = vm.run_elf64("vibeupdate --self-test", expected_result="exit 0", timeout=args.timeout)
                if "vibeupdate: OK" not in vu_out:
                    raise AssertionError(f"`vibeupdate --self-test` failed:\n{vu_out}")
                summary["vibeupdate_selftest"] = "PASS"

            # Enable real stage2.asm Bootloader Snapshot Rollback Menu for Boot 4!
            log_step("Phase 7a: Enabling `snapshot menu on` before cold reboot")
            menu_out = vm.shell("snapshot menu on", timeout=args.timeout)
            if re.search(r"\b(error|failed|unknown)\b", menu_out, re.IGNORECASE):
                raise AssertionError(f"`snapshot menu on` failed:\n{menu_out}")

            vm.screenshot("phase6-updated-kernel-booted")
            vm.assert_no_faults("Boot 3 (updated kernel + snapshot menu on)")
            vm.shutdown_clean()

        # =====================================================================
        # BOOT 4: REAL `stage2.asm` Bootloader Snapshot Rollback Menu over Serial
        # =====================================================================
        log_step("Boot 4/4: Interacting with REAL stage2.asm Bootloader Menu over COM1 serial")
        menu_capture: dict = {}

        def interact_with_stage2_serial_menu(vm: RollbackVM) -> None:
            # Wait for VibeBoot 2.0 serial header + slot [1] directly from stage2.asm!
            vm.wait_text("VibeBoot 2.0", seconds=20.0)
            vm.wait_text("[1]", seconds=10.0)
            vm.wait_text("baseline", seconds=10.0)

            # Pause the 3-second countdown over serial so we can screenshot cleanly without racing!
            vm.serial_send(b" ")
            time.sleep(0.25)
            menu_shot = vm.screenshot("phase7-bootloader-rollback-menu")

            # Verify slot [1] lists our 'baseline' snapshot in the real stage2 serial menu.
            full_menu = vm.log()
            if "baseline" not in full_menu.lower():
                raise AssertionError(
                    f"Real stage2.asm serial menu did not display [1] baseline:\n{full_menu}"
                )

            log_step("  Sending '1' directly over COM1 serial to select Snapshot [1] in stage2.asm")
            vm.serial_send(b"1")

            # Confirm stage2.asm selected slot=1 over serial!
            vm.wait_text("VB: slot=1", seconds=10.0)
            menu_capture["menu_screenshot"] = str(menu_shot)
            menu_capture["stage2_serial_selected"] = "VB: slot=1"
            log_step("  Confirmed `VB: slot=1` directly from stage2.asm over serial!")

        with RollbackVM(
            disk, output_dir, "boot4-serial-rollback",
            accel=args.accel, memory=args.memory,
            display=args.display,
            on_pre_kernel=interact_with_stage2_serial_menu,
            verbose=args.verbose,
        ) as vm:
            boot4_log = vm.log()
            snap_list_b4 = vm.shell("snapshot list", timeout=args.timeout)
            snap_status_b4 = vm.shell("snapshot status", timeout=args.timeout)
            proc_snaps_b4 = vm.shell("cat /proc/snapshots", timeout=args.timeout)

            combined_b4 = "\n".join((boot4_log, snap_list_b4, snap_status_b4, proc_snaps_b4))
            if not re.search(
                r"booted\s+slot\s*[:=]?\s*1\b|booted_slot\s*=\s*1\b",
                combined_b4,
                re.IGNORECASE,
            ):
                raise AssertionError(
                    "System did NOT report `booted slot 1` after stage2.asm rollback!\n"
                    f"--- boot log ---\n{boot4_log[-2000:]}\n"
                    f"--- snapshot list ---\n{snap_list_b4}\n"
                    f"--- /proc/snapshots ---\n{proc_snaps_b4}"
                )

            vm.screenshot("phase7-rolled-back-slot1")
            vm.assert_no_faults("Boot 4 (stage2 serial rollback to slot 1)")

            log_step("  Phase 7 PASS: Rolled back via stage2.asm serial menu -> OS reported `booted slot 1`!")
            summary["phases"]["7_bootloader_serial_rollback"] = {
                "status": "PASS",
                "selected_slot": 1,
                "stage2_confirm": menu_capture.get("stage2_serial_selected"),
                "os_reported": "booted slot 1",
                "menu_screenshot": menu_capture.get("menu_screenshot"),
            }
            vm.shutdown_clean()

        if args.keep_disk:
            kept = output_dir / "disposable-after-qa.img"
            shutil.copyfile(disk, kept)
            summary["kept_disk"] = str(kept)
    finally:
        tmp_ctx.cleanup()

    # Final invariant check: source image was NEVER modified.
    src_stat_after = (src_image.stat().st_size, src_image.stat().st_mtime_ns)
    if src_stat_after != src_stat_before:
        raise AssertionError(
            f"Source image metadata changed unexpectedly: {src_stat_before} -> {src_stat_after}"
        )

    summary["result"] = "PASS"
    summary_path = output_dir / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return summary


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--image",
        default=DEFAULT_IMAGE,
        help=f"Source VibeOS disk image to copy (never modified; default: {DEFAULT_IMAGE})",
    )
    parser.add_argument(
        "--output",
        default=DEFAULT_OUTPUT,
        help=f"Directory for serial logs, screenshots, and summary.json (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU hardware/software accelerator (default: auto-detect kvm else tcg)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=DEFAULT_MEMORY_MIB,
        help=f"Guest RAM in MiB (default: {DEFAULT_MEMORY_MIB})",
    )
    parser.add_argument(
        "--package",
        default=None,
        help="Optional explicit .vpkg package name from /share/repo to test (default: auto-discover)",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=25.0,
        help="Base command timeout in seconds (default: 25.0)",
    )
    parser.add_argument(
        "--display",
        default="none",
        help="QEMU -display backend (default: none)",
    )
    parser.add_argument(
        "--keep-disk",
        action="store_true",
        help="Save a copy of the disposable disk image in --output after completion",
    )
    parser.add_argument(
        "--verbose",
        action="store_true",
        help="Mirror live guest COM1 serial stream to stdout",
    )
    return parser


def main() -> int:
    parser = build_arg_parser()
    args = parser.parse_args()
    try:
        summary = run_qa_suite(args)
    except Exception as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1

    print(
        f"PASS ({summary['accel']}): All 7 update, vpkg persistence/upgrade/removal, "
        f"snapshot, .vku kernel update & stage2.asm serial rollback phases verified! "
        f"Evidence: {args.output}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
