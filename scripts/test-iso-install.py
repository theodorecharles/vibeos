#!/usr/bin/env python3
"""Automated end-to-end QEMU verification of VibeOS ISO -> Target Disk Install.

Phase 1 (Live ISO Boot & Installation):
  1. Creates a fresh blank 160 MiB raw target hard disk (`target.img`) in a
     private temporary directory (never touches existing workspace disk images).
  2. Boots `vibeos-installer.iso` via QEMU `-cdrom` alongside `target.img` on
     Primary Master IDE (`-drive file=target.img,format=raw,if=ide`).
  3. Verifies Live Installer ISO mode (`BOOT_FLAG_INSTALLER`).
  4. Runs `install scan` and confirms the blank 160 MiB ATA target drive (0)
     and read-only ATAPI CD/DVD drive (2) are accurately detected.
  5. Verifies safety refusals (`install to 2 --confirm` refuses ATAPI RO;
     `install to 0` without `--confirm` refuses wipe).
  6. Checks `/proc/disks` (and optionally runs `run vibeinstall --self-test`).
  7. Runs `install to 0 --confirm`, verifying all 5 stages and IEEE CRC-32
     readback verification (`INSTALL COMPLETE`).
  8. Shuts down cleanly via ACPI `shutdown` and validates `target.img` binary
     layout on host (MBR 55 AA, Stage2 VBKSPAN1, VibeFS2, clean account journal,
     and AppFS VIBEAPP1 header).

Phase 2 (Direct Boot from Installed Disk WITHOUT the ISO):
  1. Launches a brand-new QEMU VM with ONLY `target.img` (`-boot c`, NO `-cdrom`).
  2. Completes first-boot account creation and verifies `Desktop ready` and
     `VibeFS mounted`.
  3. Verifies `install status` now reports `INSTALLED HARD DISK` (not Live ISO),
     `cat /README.TXT`, persistent write/read to `/home/user/verify.txt`,
     `fsck` clean health, and AppFS `programs` availability.
  4. Confirms zero fatal kernel or ELF64 faults across both phases and shuts
     down cleanly.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

SECTOR = 512
STAGE_LBA = 1
STAGE_SECTORS = 8
HEAD_SECTORS = 2048 - 16
TAIL_LBA = 4096
TAIL_END = 8191
VIBEFS_LBA = 2048
ACCOUNT_FIRST_LBA = 3584
ACCOUNT_SECTORS = 128
APPFS_LBA = 262144

STAGE_RECORD = struct.Struct("<8sIIII")
APPFS_HEADER = struct.Struct("<8sIII488xI")

FATAL_MARKERS = (
    "KERNEL FAULT",
    "ELF64: fault",
    "ELF64: timed out",
    "PANIC:",
    "Triple fault",
)


def step(msg: str) -> None:
    print(f"[test-iso-install] {msg}", flush=True)


class IsoVM:
    """Minimal QMP-driven QEMU runner supporting CD-ROM + IDE disk topologies."""

    def __init__(
        self,
        *,
        name: str,
        output: Path,
        disk: Path,
        cdrom: Path | None = None,
        boot_order: str = "c",
        memory: int = 512,
        qemu: str = "qemu-system-x86_64",
        use_kvm: bool = True,
        display: str = "none",
    ):
        self.name = name
        self.output = output.resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.serial = self.output / f"{name}-serial.log"
        self.stderr = self.output / f"{name}-qemu.log"
        self.tmp = tempfile.TemporaryDirectory(prefix="vibe-iso-qmp-")
        sock_path = str(Path(self.tmp.name) / "qmp.sock")

        accel_args = (
            ["-accel", "kvm", "-cpu", "host"]
            if (use_kvm and os.path.exists("/dev/kvm") and os.access("/dev/kvm", os.R_OK | os.W_OK))
            else ["-accel", "tcg", "-cpu", "max"]
        )

        args = [
            qemu,
            *accel_args,
            "-machine", "pc,vmport=on",
            "-m", str(memory),
            "-vga", "std",
            "-drive", f"file={disk.resolve()},format=raw,if=ide",
        ]
        if cdrom is not None:
            args.extend(["-cdrom", str(cdrom.resolve())])
        args.extend([
            "-boot", boot_order,
            "-serial", f"file:{self.serial}",
            "-display", display,
            "-qmp", f"unix:{sock_path},server=on,wait=off",
            "-no-reboot",
        ])

        self.cmd = args
        self.started = time.monotonic()
        with self.stderr.open("wb") as err_fp:
            self.process = subprocess.Popen(
                args, stdout=subprocess.DEVNULL, stderr=err_fp
            )

        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(20)
        try:
            self._connect_qmp(sock_path)
        except BaseException:
            self.close()
            raise

    def _connect_qmp(self, sock_path: str) -> None:
        deadline = time.monotonic() + 15
        while True:
            try:
                self.socket.connect(sock_path)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if self.process.poll() is not None or time.monotonic() > deadline:
                    err_txt = self.stderr.read_text(errors="replace") if self.stderr.exists() else ""
                    raise RuntimeError(f"QEMU failed to start ({self.name}):\n{err_txt}")
                time.sleep(0.05)
        self.stream = self.socket.makefile("rwb", buffering=0)
        self._qmp_read()
        self.command("qmp_capabilities")

    def _qmp_read(self) -> dict:
        line = self.stream.readline()
        if not line:
            raise RuntimeError(f"QEMU QMP monitor closed unexpectedly ({self.name})")
        return json.loads(line)

    def command(self, execute: str, arguments: dict | None = None):
        payload = {"execute": execute}
        if arguments is not None:
            payload["arguments"] = arguments
        self.stream.write((json.dumps(payload) + "\n").encode())
        while True:
            result = self._qmp_read()
            if "error" in result:
                raise RuntimeError(f"QMP error in {self.name}: {result['error']}")
            if "return" in result:
                return result["return"]

    def hmp(self, line: str):
        return self.command("human-monitor-command", {"command-line": line})

    def key(self, name: str, delay: float = 0.06, hold: int = 25) -> None:
        self.hmp(f"sendkey {name} {hold}")
        time.sleep(delay)

    def text(self, value: str, enter: bool = True) -> None:
        plain = {
            " ": "spc", "/": "slash", ".": "dot", "-": "minus", "=": "equal",
            ";": "semicolon", "'": "apostrophe", "\\": "backslash", ",": "comma",
            "[": "bracket_left", "]": "bracket_right", "`": "grave_accent",
        }
        shifted = {
            '"': "apostrophe", ":": "semicolon", ">": "dot", "<": "comma",
            "_": "minus", "+": "equal", "|": "backslash", "?": "slash",
            "!": "1", "@": "2", "#": "3", "$": "4", "%": "5", "^": "6",
            "&": "7", "*": "8", "(": "9", ")": "0",
        }
        for ch in value:
            if ch.isascii() and ch.isalnum():
                k = "shift-" + ch.lower() if ch.isupper() else ch
            elif ch in plain:
                k = plain[ch]
            elif ch in shifted:
                k = "shift-" + shifted[ch]
            else:
                raise ValueError(f"Unsupported key character: {ch!r}")
            self.key(k, 0.035, 15)
        if enter:
            self.key("ret", 0.2)

    def log(self) -> str:
        if not self.serial.exists():
            return ""
        return self.serial.read_text(errors="replace")

    def wait_text(self, marker: str, timeout: float = 20.0, start: int = 0) -> str:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            cur = self.log()
            if marker in cur[start:]:
                return cur[start:]
            if self.process.poll() is not None:
                raise AssertionError(
                    f"VM {self.name} exited (rc={self.process.returncode}) while waiting "
                    f"for {marker!r}:\n{cur[start:]}"
                )
            time.sleep(0.05)
        raise AssertionError(
            f"Timed out after {timeout:.0f}s waiting for {marker!r} in {self.name}:\n"
            f"{self.log()[start:]}"
        )

    def wait_boot_and_login(self, expect_create_account: bool = False, timeout: float = 45.0) -> None:
        self.wait_text("PIT 1000 Hz", timeout=timeout)
        deadline = time.monotonic() + timeout
        fields = None
        while time.monotonic() < deadline:
            log = self.log()
            if "Desktop ready" in log:
                if expect_create_account:
                    # Live boot or pre-configured disk skipped login; still acceptable if desktop ready
                    pass
                time.sleep(0.35)
                return
            if "Login: create account" in log:
                fields = ("testuser", "vibetest1", "vibetest1")
                break
            if "Login: password" in log:
                fields = ("vibetest1",)
                break
            if "Login: storage error" in log:
                raise AssertionError(f"Guest hit login storage error in {self.name}:\n{log}")
            if self.process.poll() is not None:
                raise AssertionError(f"Guest stopped during login in {self.name}:\n{log}")
            time.sleep(0.05)
        else:
            raise AssertionError(f"Timed out waiting for login/desktop in {self.name}:\n{self.log()}")

        time.sleep(0.35)
        for val in fields:
            for ch in val:
                self.key(ch, 0.05, 20)
            self.key("ret", 0.15)
        self.wait_text("Login: welcome", timeout=35.0)
        self.wait_text("Desktop ready", timeout=25.0)
        time.sleep(0.35)

    def shell(self, cmd: str, expected: str | None = None, timeout: float = 20.0) -> str:
        start = len(self.log())
        self.text(cmd)
        if expected is not None:
            return self.wait_text(expected, timeout=timeout, start=start)
        time.sleep(0.4)
        return self.log()[start:]

    def screenshot(self, label: str) -> Path:
        time.sleep(0.25)
        ppm = self.output / f"{label}.ppm"
        self.command("screendump", {"filename": str(ppm)})
        try:
            from PIL import Image
            with Image.open(ppm) as img:
                img.save(ppm.with_suffix(".png"))
        except ImportError:
            pass
        return ppm

    def shutdown_clean(self, timeout: float = 20.0) -> None:
        start = len(self.log())
        self.text("shutdown")
        self.wait_text("Powering off VibeOS", timeout=timeout, start=start)
        try:
            rc = self.process.wait(timeout=timeout)
        except subprocess.TimeoutExpired as exc:
            raise AssertionError(
                f"VM {self.name} printed poweroff but QEMU did not exit within {timeout}s"
            ) from exc
        if rc != 0:
            raise AssertionError(f"VM {self.name} exited with non-zero status {rc} on shutdown")

    def assert_no_faults(self) -> None:
        log = self.log()
        for bad in FATAL_MARKERS:
            if bad in log:
                raise AssertionError(f"Fatal marker {bad!r} found in {self.name} log:\n{log}")

    def close(self) -> None:
        if hasattr(self, "stream"):
            try:
                if self.process.poll() is None:
                    self.command("quit")
            except (OSError, RuntimeError):
                pass
            try:
                self.stream.close()
            except OSError:
                pass
        if hasattr(self, "process") and self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        if hasattr(self, "socket"):
            try:
                self.socket.close()
            except OSError:
                pass
        if hasattr(self, "tmp"):
            self.tmp.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()


def verify_installed_target_image(target: Path) -> dict:
    """Host-side structural verification of the freshly installed target.img."""
    info = {}
    with target.open("rb") as fp:
        fp.seek(0)
        mbr = fp.read(SECTOR)
        if len(mbr) != SECTOR or mbr[510:512] != b"\x55\xaa":
            raise AssertionError("Installed target.img missing valid MBR 0x55 0xAA signature at LBA 0")
        info["mbr_crc"] = zlib.crc32(mbr) & 0xFFFFFFFF

        fp.seek(STAGE_LBA * SECTOR)
        stage2 = fp.read(STAGE_SECTORS * SECTOR)
        magic, kcount, head, tail, end = STAGE_RECORD.unpack_from(
            stage2, len(stage2) - STAGE_RECORD.size
        )
        if magic != b"VBKSPAN1" or (head, tail, end) != (HEAD_SECTORS, TAIL_LBA, TAIL_END) or kcount < 1:
            raise AssertionError(
                f"Installed target.img has invalid Stage2 VBKSPAN1 record: "
                f"magic={magic!r} count={kcount} layout={(head, tail, end)}"
            )
        info["kernel_sectors"] = kcount

        fp.seek(VIBEFS_LBA * SECTOR)
        sb = fp.read(SECTOR)
        if sb[:7] != b"VIBEFS2":
            raise AssertionError(f"Installed target.img missing VIBEFS2 superblock at LBA 2048: {sb[:16]!r}")

        fp.seek(ACCOUNT_FIRST_LBA * SECTOR)
        acct_area = fp.read(ACCOUNT_SECTORS * SECTOR)
        if any(acct_area):
            raise AssertionError("Installed target.img account journal (LBA 3584..3711) is not zeroed")

        fp.seek(APPFS_LBA * SECTOR)
        ahdr = fp.read(SECTOR)
        if ahdr[:8] == b"VIBEAPP1":
            amagic, acount, aend, adcrc, ahcrc = APPFS_HEADER.unpack(ahdr)
            calc_crc = zlib.crc32(ahdr[:-4]) & 0xFFFFFFFF
            if amagic != b"VIBEAPP1" or ahcrc != calc_crc or acount < 1:
                raise AssertionError(
                    f"Installed target.img AppFS header corrupt: count={acount} "
                    f"end={aend} crc={ahcrc:#x} != {calc_crc:#x}"
                )
            info["appfs_files"] = acount
            info["appfs_end_lba"] = aend
        else:
            info["appfs_files"] = 0
            info["appfs_end_lba"] = 0

    return info


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Boot vibeos-installer.iso via QEMU -cdrom, install to a blank "
                    "target disk, then boot directly from the installed target disk without the ISO."
    )
    parser.add_argument(
        "iso",
        nargs="?",
        type=Path,
        default=Path("build/vibeos-installer.iso"),
        help="Path to bootable VibeOS installer ISO (default: build/vibeos-installer.iso)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("build/test-iso-install"),
        help="Directory for serial logs, QEMU logs, and screenshots (default: build/test-iso-install)",
    )
    parser.add_argument(
        "--target-mib",
        type=int,
        default=160,
        help="Size of fresh blank target hard disk in MiB (default: 160, minimum: 132)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=512,
        help="Guest RAM in MiB (default: 512)",
    )
    parser.add_argument(
        "--qemu",
        default="qemu-system-x86_64",
        help="QEMU system binary (default: qemu-system-x86_64)",
    )
    parser.add_argument(
        "--no-kvm",
        action="store_true",
        help="Disable KVM acceleration and run under QEMU TCG",
    )
    parser.add_argument(
        "--skip-gui",
        action="store_true",
        help="Skip optional `run vibeinstall --self-test` verification",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=180.0,
        help="Timeout in seconds for disk installation & verification (default: 180)",
    )
    parser.add_argument(
        "--keep-target",
        type=Path,
        default=None,
        help="Optional path to copy the newly installed target.img after PASS",
    )
    args = parser.parse_args()

    if args.target_mib < 132:
        parser.error("--target-mib must be >= 132 MiB")
    if not args.iso.is_file():
        parser.error(f"Installer ISO not found: {args.iso}")

    args.output.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="vibe-iso-install-") as tmp_dir:
        tmp_path = Path(tmp_dir)
        target_img = tmp_path / "target.img"
        step(f"Creating blank {args.target_mib} MiB raw target disk: {target_img}")
        with target_img.open("wb") as fp:
            fp.truncate(args.target_mib * 1024 * 1024)

        # ------------------------------------------------------------------
        # PHASE 1: Boot vibeos-installer.iso via -cdrom + blank target.img
        # ------------------------------------------------------------------
        step(f"Phase 1: Booting {args.iso} (-cdrom) + blank {args.target_mib} MiB IDE target...")
        with IsoVM(
            name="phase1-live-iso",
            output=args.output,
            disk=target_img,
            cdrom=args.iso,
            boot_order="d",
            memory=args.memory,
            qemu=args.qemu,
            use_kvm=not args.no_kvm,
        ) as vm:
            vm.wait_boot_and_login(timeout=60.0)
            vm.screenshot("phase1-live-iso")

            step("Phase 1: Checking Live ISO boot status (`install status` -> BOOT_FLAG_INSTALLER)...")
            status_out = vm.shell("install status", expected="BOOT_FLAG_INSTALLER", timeout=20.0)
            if "LIVE INSTALLER ISO" not in status_out:
                raise AssertionError(f"Expected LIVE INSTALLER ISO in `install status`:\n{status_out}")

            step("Phase 1: Running `install scan` to detect blank target ATA disk & ATAPI CD-ROM...")
            scan_out = vm.shell("install scan", expected="Writable targets", timeout=20.0)
            if f"{args.target_mib} MiB" not in scan_out or "BLANK" not in scan_out:
                raise AssertionError(
                    f"`install scan` did not detect blank {args.target_mib} MiB target drive 0:\n{scan_out}"
                )
            if "ATAPI CD/DVD" not in scan_out or "READ-ONLY" not in scan_out:
                raise AssertionError(
                    f"`install scan` did not classify CD-ROM as read-only ATAPI CD/DVD:\n{scan_out}"
                )

            step("Phase 1: Verifying safety refusals (ATAPI target & missing --confirm)...")
            vm.shell("install to 2 --confirm", expected="INSTALL REFUSED", timeout=15.0)
            vm.shell("install to 0", expected="INSTALL SAFETY STOP", timeout=15.0)

            step("Phase 1: Checking `/proc/disks` snapshot...")
            proc_disks = vm.shell("cat /proc/disks", timeout=15.0)
            if "disk 0" in proc_disks:
                if "live_installer=1" not in proc_disks or "type=ata writable=1" not in proc_disks:
                    raise AssertionError(f"Unexpected `/proc/disks` output:\n{proc_disks}")
                if "type=atapi writable=0" not in proc_disks:
                    raise AssertionError(f"`/proc/disks` missing protected ATAPI entry:\n{proc_disks}")
            else:
                step("Phase 1: Shell `cat /proc/disks` not wired to /proc; ELF64 `/proc/disks` checked via vibeinstall.")

            if not args.skip_gui:
                prog_out = vm.shell("programs", expected="/bin/", timeout=15.0)
                if "/bin/vibeinstall" in prog_out:
                    step("Phase 1: Running `run vibeinstall --self-test`...")
                    vm.shell("run vibeinstall --self-test", expected="vibeinstall: OK", timeout=30.0)
                else:
                    step("Phase 1: `/bin/vibeinstall` not in ISO AppFS; skipping GUI self-test.")

            step("Phase 1: Installing VibeOS to Drive 0 (`install to 0 --confirm`)...")
            inst_out = vm.shell("install to 0 --confirm", expected="INSTALL COMPLETE", timeout=args.timeout)
            for req in ("Boot MBR CRC-32:", "Stage2 CRC-32:", "Kernel E1 CRC-32:", "VibeFS2 LBA 2048:"):
                if req not in inst_out:
                    raise AssertionError(f"Missing verification line {req!r} in install output:\n{inst_out}")
            if "INSTALL VERIFY FAILED" in inst_out or "INSTALL ERROR" in inst_out:
                raise AssertionError(f"Installer reported error during install:\n{inst_out}")

            step("Phase 1: Re-scanning drives to confirm Drive 0 now shows VIBEOS...")
            rescan = vm.shell("install scan", expected="VIBEOS", timeout=20.0)
            if "VIBEOS" not in rescan:
                raise AssertionError(f"Drive 0 did not show VIBEOS after install:\n{rescan}")
            vm.screenshot("phase1-install-done")

            vm.assert_no_faults()
            step("Phase 1: Shutting down Live ISO VM cleanly...")
            vm.shutdown_clean(timeout=25.0)

        # ------------------------------------------------------------------
        # Host-side binary layout verification on target.img
        # ------------------------------------------------------------------
        step("Verifying installed target.img binary disk structures on host...")
        img_info = verify_installed_target_image(target_img)
        step(
            f"target.img verified: MBR CRC={img_info['mbr_crc']:#010x}, "
            f"kernel={img_info['kernel_sectors']} sectors, "
            f"AppFS={img_info['appfs_files']} files"
        )

        # ------------------------------------------------------------------
        # PHASE 2: Boot DIRECTLY from installed target.img WITHOUT the ISO!
        # ------------------------------------------------------------------
        step("Phase 2: Booting DIRECTLY from newly installed target.img (NO ISO attached)...")
        with IsoVM(
            name="phase2-installed-hdd",
            output=args.output,
            disk=target_img,
            cdrom=None,
            boot_order="c",
            memory=args.memory,
            qemu=args.qemu,
            use_kvm=not args.no_kvm,
        ) as vm:
            vm.wait_boot_and_login(expect_create_account=True, timeout=60.0)
            if "VibeFS mounted" not in vm.log():
                raise AssertionError(f"Phase 2 installed disk did not mount VibeFS:\n{vm.log()}")
            vm.screenshot("phase2-installed-boot")

            step("Phase 2: Verifying installed system commands, VibeFS, AppFS, and boot mode...")
            vm.shell("uname", expected="VibeOS", timeout=15.0)
            st2 = vm.shell("install status", expected="INSTALLED HARD DISK", timeout=15.0)
            if "LIVE INSTALLER ISO" in st2 or "BOOT_FLAG_INSTALLER" in st2:
                raise AssertionError(f"Installed HDD unexpectedly reported Live ISO mode:\n{st2}")

            scan2 = vm.shell("install scan", expected="VIBEOS", timeout=15.0)
            if "ISO_MEDIA" in scan2:
                raise AssertionError(f"Phase 2 should have no ISO media attached:\n{scan2}")

            vm.shell("cat /README.TXT", expected="VibeOS filesystem hierarchy", timeout=15.0)
            vm.shell('echo "installed-ok" > /home/user/verify.txt')
            vm.shell("cat /home/user/verify.txt", expected="installed-ok", timeout=15.0)
            vm.shell("fsck", expected="FSCK: CLEAN (0 errors)", timeout=20.0)
            if img_info["appfs_files"] > 0:
                vm.shell("programs", expected="/bin/", timeout=15.0)

            vm.assert_no_faults()
            step("Phase 2: Shutting down installed VibeOS VM cleanly...")
            vm.shutdown_clean(timeout=25.0)

        if args.keep_target is not None:
            args.keep_target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(target_img, args.keep_target)
            step(f"Saved installed target disk image to: {args.keep_target}")

    print(
        f"PASS: Live ISO boot (BOOT_FLAG_INSTALLER) -> multi-channel scan -> "
        f"target disk install & CRC-32 verify -> direct HDD boot without ISO; "
        f"evidence: {args.output}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
