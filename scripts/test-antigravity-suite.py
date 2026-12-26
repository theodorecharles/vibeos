#!/usr/bin/env python3
"""Comprehensive black-box QEMU verification suite for VibeOS Antigravity.

Tests all new kernel shell tools, storage integrity utilities, diagnostics,
notifications, accessibility features, native Studio GUI apps, tabbed Settings
and System views, all 17 native x86-64 ELF64 userland binaries, and cold-reboot
persistence on a disposable copy (or ephemeral snapshot) of the supplied disk
image. Never modifies the input image.
"""

import argparse
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import sys
import tempfile
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]

NEW_ELF64_BINS = (
    "calc",
    "cal",
    "grep",
    "sort",
    "diff",
    "hash",
    "hex",
    "csv",
    "json",
    "base64",
    "compress",
    "vpak",
    "units",
    "bench64",
    "sysdiag",
    "search64",
    "fmt",
)


class SuiteVM(VM):
    """VM wrapper with extended ASCII typing, strict assertions, and ELF64 helper."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def text(self, value, enter=True):
        """Send printable ASCII text including {, }, ~, and newlines."""
        for part in re.split(r"([{}~\n])", value):
            if part == "\n":
                self.key("ret", .08, 15)
            elif part in self.EXTRA_SHIFTED:
                self.key("shift-" + self.EXTRA_SHIFTED[part], .035, 15)
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", .2)

    def shell(self, line, expected=None, timeout=15):
        """Execute a shell command (asserting INPUT_MAX < 128) and wait for output."""
        if len(line) >= 127:
            raise ValueError(f"Shell command exceeds INPUT_MAX (127): {len(line)} chars: {line!r}")
        offset = len(self.log())
        self.text(line, enter=True)
        if expected is not None:
            checks = (expected,) if isinstance(expected, str) else tuple(expected)
            for needle in checks:
                self.wait_text(needle, seconds=timeout, start=offset)
        return self.log()[offset:]

    def program(self, command, *expected, result="exit 0", timeout=25):
        """Run an ELF64 userland binary via `run`, assert exit status and output."""
        start = len(self.log())
        self.shell("run " + command)
        self.wait_text("ELF64: " + result + "\n", seconds=timeout, start=start)
        out = self.log()[start:]
        for needle in expected:
            if needle not in out:
                raise AssertionError(
                    f"`run {command}` missing {needle!r} in guest output:\n{out}"
                )
        return out

    def capture(self, name):
        """Take a QEMU screendump (PPM + PNG when Pillow is installed) and verify it."""
        path = self.screenshot(name)
        if not path.is_file() or path.stat().st_size == 0:
            raise AssertionError(f"Screenshot {path} was not created or is empty")
        return path

    def assert_no_fault(self, stage):
        """Fail immediately if the kernel reported any fault."""
        log = self.log()
        if "KERNEL FAULT" in log:
            raise AssertionError(f"KERNEL FAULT detected during {stage}:\n{log[-4000:]}")


def step(msg):
    print(f"[qa-suite] {msg}", flush=True)


def test_shell_tools(vm):
    """Section 1: Shell tools, environment variables, aliases, text pipelines."""
    step("1/6 Shell tools, environment variables, and aliases")

    out = vm.shell("date", " UTC")
    if not re.search(
        r"\b(?:Sun|Mon|Tue|Wed|Thu|Fri|Sat)\s+\d{4}-\d{2}-\d{2}\s+\d{2}:\d{2}:\d{2}\s+UTC\b",
        out,
    ):
        raise AssertionError(f"`date` output did not match expected RTC format:\n{out}")

    vm.shell("cal 12 2026", ("December 2026", "Su Mo Tu We Th Fr Sa", "31"))
    vm.shell('calc "2*(3+4)+sqrt(81)"', "\n23\n")

    vm.shell("set FOO=hello")
    vm.shell("env", "FOO=hello")
    vm.shell("echo $FOO", "\nhello\n")

    vm.shell("alias hi='echo hi-alias'")
    vm.shell("hi", "\nhi-alias\n")

    vm.shell("which calc", "calc: shell built-in")
    vm.shell("which wc", "wc: shell built-in")
    vm.shell("which base64", "/bin/base64")

    # Text processing tools on unsorted duplicate lines.
    vm.shell(
        'write /home/user/qa-lines.txt "10,banana\\n2,apple\\n2,apple\\n30,cherry\\n10,banana\\n"',
        "OK",
    )
    vm.shell(
        "sort -u /home/user/qa-lines.txt",
        "10,banana\n2,apple\n30,cherry\n",
    )
    vm.shell(
        "sort -rn /home/user/qa-lines.txt",
        "30,cherry\n10,banana\n10,banana\n2,apple\n2,apple\n",
    )
    vm.shell(
        "uniq -c /home/user/qa-lines.txt",
        ("   1 10,banana", "   2 2,apple", "   1 30,cherry"),
    )
    vm.shell(
        "nl /home/user/qa-lines.txt",
        ("   1  10,banana", "   2  2,apple", "   4  30,cherry", "   5  10,banana"),
    )
    vm.shell(
        "rev /home/user/qa-lines.txt",
        ("ananab,01", "elppa,2", "yrrehc,03"),
    )
    vm.shell(
        "tr a-z A-Z /home/user/qa-lines.txt",
        ("10,BANANA", "2,APPLE", "30,CHERRY"),
    )
    vm.shell(
        "cut -d , -f 2 /home/user/qa-lines.txt",
        "banana\napple\napple\ncherry\nbanana\n",
    )

    # diff: identical and different files.
    vm.shell(
        "diff /home/user/qa-lines.txt /home/user/qa-lines.txt",
        "FILES ARE IDENTICAL",
    )
    vm.shell('write /home/user/qa-lines2.txt "10,banana\\n2,apricot\\n"', "OK")
    vm.shell(
        "diff /home/user/qa-lines.txt /home/user/qa-lines2.txt",
        ("2: - 2,apple", "2: + 2,apricot"),
    )

    vm.shell("time echo timed-ok", ("\ntimed-ok\n", "ELAPSED MS:"))
    vm.assert_no_fault("section 1 (shell tools)")


def test_storage_reliability(vm):
    """Section 2: fsck, write verification, CRC-32, diskinfo, fsmanifest, appfsck."""
    step("2/6 Storage reliability and verification")

    vm.shell("fsck", ("FSCK: superblock OK, directory OK", "FSCK: CLEAN (0 errors)"))
    vm.shell("fsck verify on", "Write verification: ON")
    vm.shell('write /home/user/qa-ver.txt "verify-payload-42"', "OK")
    vm.shell("cat /home/user/qa-ver.txt", "verify-payload-42")

    crc_out = vm.shell("crc32 /home/user/notes.txt", "/home/user/notes.txt")
    crc_match = re.search(r"\b([0-9a-f]{8})\s+\d+\s+/home/user/notes\.txt", crc_out)
    if not crc_match:
        raise AssertionError(f"`crc32 /home/user/notes.txt` output invalid:\n{crc_out}")
    notes_crc32 = crc_match.group(1)

    vm.shell(
        "diskinfo",
        (
            "VibeFS2 Storage Geometry:",
            "Write verify: ON",
            "fail: 0)",
            "AppFS Volume",
            "mounted,",
        ),
    )

    vm.shell("fsmanifest save", "Manifest saved: /etc/fs-manifest.txt")
    vm.shell("fsmanifest verify", ("Manifest verify:", "0 CHANGED, 0 MISSING"))

    vm.shell("appfsck", ("AppFS check:", "0 failed - PASS"), timeout=60)

    # Turn off write-verify and remove temporary scratch files to preserve VibeFS slots.
    vm.shell("fsck verify off", "Write verification: OFF")
    vm.shell("rm /home/user/qa-lines.txt /home/user/qa-lines2.txt /home/user/qa-ver.txt", "OK")
    vm.assert_no_fault("section 2 (storage reliability)")
    return notes_crc32


def test_diagnostics_notify_a11y(vm):
    """Section 3: Diagnostics, dmesg, notifications/DND, and accessibility."""
    step("3/6 Diagnostics, dmesg, notifications, and accessibility")

    vm.shell("diag", ("DIAGNOSTICS:", "10/10 PASS"), timeout=25)
    vm.shell(
        "diag save /home/user/qa-diag.txt",
        ("DIAGNOSTICS: 10/10 PASS", "Diagnostics saved to /home/user/qa-diag.txt"),
        timeout=25,
    )
    vm.shell(
        "cat /home/user/qa-diag.txt",
        ("VibeOS Hardware & OS Diagnostics Report", "Summary: 10/10 PASS", "Checks:"),
    )
    vm.shell("dmesg", ("ms]", "Diagnostics run:"))

    vm.shell(
        'notify "QA Test" "Hello from suite"',
        ("NOTIFY: QA Test: Hello from suite", "NOTIFICATION POSTED"),
    )
    vm.shell("notify list", ("QA Test", "Hello from suite"))
    vm.shell("notify dnd on", "Do Not Disturb: ON")
    vm.shell("notify dnd off", "Do Not Disturb: OFF")

    vm.shell("a11y status", ("Accessibility:", "contrast", "loupe"))
    vm.shell("a11y contrast on", "High contrast: on")
    vm.shell("a11y cursor on", "Large cursor: on")
    vm.shell("a11y bold on", "Bold text: on")
    vm.shell("a11y loupe on", "Screen loupe: on")
    vm.capture("a11y-active")
    vm.shell("a11y reset", "Accessibility settings reset to defaults.")

    vm.assert_no_fault("section 3 (diag/notify/a11y)")


def test_gui_apps(vm):
    """Section 4: Shared Studio productivity apps, Settings, System, and Help."""
    step("4/6 Native GUI productivity apps, Settings, System, and Help")

    # Calculator (app_calc_key consumes KEY_ESC to clear, so close Studio via Alt+F4 then Esc).
    vm.shell("calc")
    time.sleep(.35)
    vm.text("12*12", enter=True)
    vm.capture("studio-calc")
    vm.key("alt-f4", .25)
    vm.key("esc", .2)

    # Calendar.
    vm.shell("calendar")
    time.sleep(.35)
    vm.capture("studio-calendar")
    vm.key("esc", .25)

    # Draw + Ctrl+S save to /home/user/draw-1.bmp.
    vm.shell("draw")
    time.sleep(.35)
    offset = len(vm.log())
    vm.key("ctrl-s", .3)
    vm.wait_text("NOTIFY: Drawing Saved: /home/user/draw-1.bmp", seconds=15, start=offset)
    vm.capture("studio-draw")
    vm.key("esc", .25)
    vm.shell("ls /home/user", "draw-1.bmp")

    # Clock.
    vm.shell("clock")
    time.sleep(.35)
    vm.capture("studio-clock")
    vm.key("esc", .25)

    # Tasks + create persistent task "Verify VibeOS".
    vm.shell("tasks")
    time.sleep(.35)
    vm.key("n", .15)
    vm.text("Verify VibeOS", enter=True)
    time.sleep(.25)
    vm.capture("studio-tasks")
    vm.key("esc", .25)
    vm.shell("cat /home/user/tasks.txt", "Verify VibeOS")

    # Utilities.
    vm.shell("utils")
    time.sleep(.35)
    vm.capture("studio-utils")
    vm.key("esc", .25)

    # Search CLI + Spotlight GUI (1st Esc clears active "notes" query, 2nd Esc returns to Terminal).
    vm.shell("search notes", ("notes.txt", 'for "notes"'))
    vm.shell("spotlight")
    time.sleep(.35)
    vm.capture("studio-search")
    vm.key("esc", .2)
    vm.key("esc", .25)

    # Settings: General -> Tab (Access) -> Tab (Storage) -> Esc.
    vm.shell("settings")
    time.sleep(.35)
    vm.key("tab", .25)
    vm.capture("settings-access")
    vm.key("tab", .25)
    vm.capture("settings-storage")
    vm.key("esc", .25)

    # System: Right x3 (Monitor tab) -> Right (Diagnostics tab) -> Esc.
    vm.shell("system")
    time.sleep(.35)
    for _ in range(3):
        vm.key("right", .2)
    vm.capture("system-monitor")
    vm.key("right", .2)
    vm.capture("system-diag")
    vm.key("esc", .25)

    # Help (ensure Help still opens cleanly on windows[5]).
    vm.shell("helpapp")
    time.sleep(.4)
    vm.capture("help-preserved")
    vm.key("esc", .25)

    # Confirm Terminal has focus back cleanly after the full GUI tour.
    vm.shell("echo gui-suite-ok", "\ngui-suite-ok\n")
    vm.assert_no_fault("section 4 (GUI apps)")


def test_elf64_userland(vm, notes_crc32):
    """Section 5: All 17 native x86-64 ELF64 userland binaries."""
    step("5/6 Native x86-64 ELF64 userland suite (all 17 new /bin/* binaries)")

    # Verify all 17 new binaries appear in AppFS `programs` listing.
    progs_out = vm.shell("programs; echo progs-done", "\nprogs-done\n", timeout=20)
    missing_bins = [b for b in NEW_ELF64_BINS if f"/bin/{b}" not in progs_out]
    if missing_bins:
        raise AssertionError(
            f"`programs` missing new ELF64 binaries: {missing_bins}\n{progs_out}"
        )

    # 1. calc
    vm.program("calc -t", "calc self-test: PASS")
    vm.program('calc "2**10 + 24"', "\n1048\n")

    # 2. cal
    vm.program("cal 12 2026", "December 2026", "Su", "Mo", "Sa", "31")

    # 3. hash (NIST SHA-256 + CRC-32 + FNV-1a + cross-check with kernel crc32)
    vm.program("hash --self-test", "[PASS]", "hash: self-test passed")
    hash_out = vm.program(
        "hash --all /home/user/notes.txt",
        "sha256:",
        "crc32:",
        "fnv64:",
    )
    if notes_crc32 not in hash_out:
        raise AssertionError(
            f"Userland `hash --all` CRC-32 did not match kernel `crc32` ({notes_crc32}):\n{hash_out}"
        )

    # 4. grep
    vm.program("grep -n -i notes /home/user/notes.txt", "2:Use EDIT /home/user/notes.txt")

    # 5. sort
    vm.shell('write /home/user/qa-nums.txt "42\\n7\\n100\\n7\\n-3\\n42\\n"', "OK")
    vm.program("sort -n -u /home/user/qa-nums.txt", "-3\n7\n42\n100\n")

    # 6. diff (POSIX exit 1 when files differ)
    vm.shell('write /home/user/qa-a.txt "alpha\\nbeta\\ngamma\\n"', "OK")
    vm.shell('write /home/user/qa-b.txt "alpha\\nBETA\\ngamma\\ndelta\\n"', "OK")
    vm.program(
        "diff -u /home/user/qa-a.txt /home/user/qa-b.txt",
        "--- /home/user/qa-a.txt",
        "+++ /home/user/qa-b.txt",
        "-beta",
        "+BETA",
        "+delta",
        result="exit 1",
    )

    # 7. hex (hex dump + strings extraction)
    vm.program("hex -n 64 /bin/wc", "7f 45 4c 46", "ELF")
    vm.program("hex -S 6 /bin/hash", "sha256")

    # 8. csv (table + numeric column stats)
    vm.shell('write /home/user/qa.csv "item,qty,price\\napple,10,2.5\\npear,5,4.0\\n"', "OK")
    vm.program("csv /home/user/qa.csv", "item", "apple", "pear", "2.5", "4.0")
    vm.program("csv -s /home/user/qa.csv", "qty", "15", "price", "6.5", "Rows: 2")

    # 9. json (validator + dot-path query)
    vm.shell(
        'write /home/user/qa.json \'{"user":{"name":"VibeQA","ver":3},"ok":true}\'',
        "OK",
    )
    vm.program("json -v /home/user/qa.json", "VALID JSON")
    vm.program("json -q user.name /home/user/qa.json", "VibeQA")

    # 10. base64
    vm.program('base64 -e -s "VibeOS"', "VmliZU9T")
    vm.program('base64 -d -s "VmliZU9T"', "VibeOS")

    # 11. compress (LZSS round-trip + CRC-32 verify + diff identity check)
    vm.shell(
        'write /home/user/qa-rep.txt "VibeOS-LZSS-test-block! VibeOS-LZSS-test-block!\\n"',
        "OK",
    )
    vm.shell(
        'append /home/user/qa-rep.txt "VibeOS-LZSS-test-block! VibeOS-LZSS-test-block!\\n"',
        "OK",
    )
    vm.program(
        "compress -c /home/user/qa-rep.txt /home/user/qa.vlz",
        "compress:",
        "-> /home/user/qa.vlz",
    )
    vm.program("compress -t /home/user/qa.vlz", "TEST OK:")
    vm.program(
        "compress -d /home/user/qa.vlz /home/user/qa-out.txt",
        "DECOMPRESSED OK",
        "-> /home/user/qa-out.txt",
    )
    vm.program("diff -q /home/user/qa-rep.txt /home/user/qa-out.txt", "are identical")

    # 12. vpak (create, list, verify, extract, round-trip diff)
    vm.program(
        "vpak -c /home/user/qa.vpk /home/user/qa-a.txt /home/user/qa-b.txt",
        "vpak: packed 2 files",
        "-> /home/user/qa.vpk",
    )
    vm.program("vpak -l /home/user/qa.vpk", "qa-a.txt", "qa-b.txt", "2 files,")
    vm.program("vpak -v /home/user/qa.vpk", "vpak: verified 2 files, OK")
    vm.program(
        "vpak -x /home/user/qa.vpk /home/user/unp-",
        "extracted /home/user/unp-qa-a.txt",
        "extracted /home/user/unp-qa-b.txt",
        "vpak: extracted 2/2 files",
    )
    vm.program("diff -q /home/user/qa-a.txt /home/user/unp-qa-a.txt", "are identical")

    # 13. units
    vm.program("units 100 c f", "212 F")
    vm.program("units 255 dec hex", "0xff")

    # 14. bench64
    vm.program("bench64 --quick", "BENCH64 PASS", timeout=60)

    # 15. sysdiag (reads all 5 /proc/* sources + ELF64 runtime health checks)
    vm.program(
        "sysdiag",
        "VibeOS x86-64 System Diagnostic Report",
        "/proc/sysinfo",
        "/proc/files",
        "/proc/apps",
        "/proc/windows",
        "/proc/events",
        "ELF64 Health: 5/5 PASS",
        "/proc sources: 5/5 OK",
        "SYSDIAG PASS",
        timeout=30,
    )

    # 16. search64
    vm.program("search64 notes", "/home/user/notes.txt", "Total matches:")

    # 17. fmt
    vm.program("fmt -w 30 /home/user/notes.txt", "This file lives in")
    vm.program("fmt -f /home/user/notes.txt", "Words:", "total,", "unique")

    vm.capture("elf64-suite")
    vm.assert_no_fault("section 5 (ELF64 userland)")


def prepare_persistence_state(vm):
    """Set persistent accessibility flags and flush writes before cold reboot."""
    step("6a/6 Saving persistent a11y flags and syncing disk before reboot")
    vm.shell("a11y bold on", "Bold text: on")
    vm.shell("a11y bell on", "Visual bell: on")
    vm.shell("sync", "SYNCED")
    vm.assert_no_fault("section 6a (pre-reboot sync)")


def verify_persistence_after_reboot(vm):
    """Section 6: Confirm a11y config, tasks.txt, and draw-1.bmp survived reboot."""
    step("6b/6 Verifying a11y settings, tasks.txt, and draw-1.bmp after cold reboot")
    vm.shell(
        "a11y status",
        ("bold     : on", "bell     : on", "contrast : off"),
    )
    vm.shell("cat /home/user/tasks.txt", "Verify VibeOS")
    vm.shell("ls /home/user", "draw-1.bmp")
    vm.program("hex -n 16 /home/user/draw-1.bmp", "42 4d", "BM")
    vm.shell("a11y reset", "Accessibility settings reset to defaults.")
    vm.capture("reboot-verified")
    vm.assert_no_fault("section 6b (post-reboot persistence)")


def run_suite(args):
    image_path = Path(args.image).resolve()
    if not image_path.is_file():
        raise SystemExit(f"ERROR: disk image not found: {image_path}")

    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    guest_opts = dict(
        memory=512,
        qemu="qemu-system-x86_64",
        cpu="host" if args.accel == "kvm" else "max",
        extra_args=["-accel", args.accel],
    )

    started = time.monotonic()
    reboot_verified = False

    if args.no_reboot:
        with SuiteVM(
            image_path,
            output_dir,
            name="antigravity-suite",
            snapshot=True,
            **guest_opts,
        ) as vm:
            test_shell_tools(vm)
            notes_crc32 = test_storage_reliability(vm)
            test_diagnostics_notify_a11y(vm)
            test_gui_apps(vm)
            test_elf64_userland(vm, notes_crc32)
    else:
        with tempfile.TemporaryDirectory(prefix="vibe-antigravity-") as work:
            disk = Path(work) / "vibeos.img"
            shutil.copyfile(image_path, disk)

            with SuiteVM(
                disk,
                output_dir,
                name="antigravity-suite",
                snapshot=False,
                **guest_opts,
            ) as vm:
                test_shell_tools(vm)
                notes_crc32 = test_storage_reliability(vm)
                test_diagnostics_notify_a11y(vm)
                test_gui_apps(vm)
                test_elf64_userland(vm, notes_crc32)
                prepare_persistence_state(vm)

            with SuiteVM(
                disk,
                output_dir,
                name="antigravity-reboot",
                snapshot=False,
                **guest_opts,
            ) as vm:
                verify_persistence_after_reboot(vm)
                reboot_verified = True

    elapsed = round(time.monotonic() - started, 1)
    summary = {
        "status": "PASS",
        "image": str(image_path),
        "accel": args.accel,
        "memory_mib": 512,
        "elf64_binaries_tested": list(NEW_ELF64_BINS),
        "reboot_persistence_verified": reboot_verified,
        "elapsed_seconds": elapsed,
        "output": str(output_dir),
    }
    (output_dir / "result.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(
        f"PASS ({args.accel}, {elapsed}s): Shell tools, storage verification, diag/notify/a11y, "
        f"Studio GUI + Settings + System + Help, all {len(NEW_ELF64_BINS)} ELF64 binaries"
        + (", reboot persistence" if reboot_verified else "")
        + f"; evidence: {output_dir}"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "image",
        nargs="?",
        default="build/antigravity/vibeos.img",
        help="path to VibeOS disk image (never modified)",
    )
    parser.add_argument(
        "--output",
        default="build/antigravity/qa-evidence",
        help="directory for serial logs, screenshots, and result.json",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU accelerator (defaults to kvm if /dev/kvm is accessible, else tcg)",
    )
    parser.add_argument(
        "--no-reboot",
        action="store_true",
        help="run on a direct QEMU -snapshot without the second cold-boot persistence pass",
    )
    args = parser.parse_args()
    run_suite(args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
