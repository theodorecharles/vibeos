#!/usr/bin/env python3
"""Build and execute C programs entirely in a disposable VibeOS guest."""

import argparse
import os
from pathlib import Path
import re
import runpy
import secrets
import shutil
import tempfile

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
DEMO = Path(__file__).resolve().parents[1] / "tests/vibecc/demo.c"
DEMO_OUTPUT = "Sum of squares = 55\nELF magic = 7f\n"


class CompilerVM(VM):
    def text(self, value, enter=True):
        # Extend the shared keyboard helper for multiline C input in Editor.
        keys = {"{": "shift-bracket_left", "}": "shift-bracket_right", "\n": "ret"}
        for part in re.split(r"([{}\n])", value):
            if part in keys:
                self.key(keys[part])
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", .2)

    def native(self, command, expected, code=0):
        start = len(self.log())
        self.shell(command)
        self.wait_text(f"ELF64: exit {code}\n", seconds=20, start=start)
        log = self.log()[start:]
        if expected not in log:
            raise AssertionError(f"{command!r} missing {expected!r} in guest output\n{log}")

    def edit(self, path, source):
        self.shell("edit " + path)
        self.text(source, enter=False)
        start = len(self.log())
        self.key("ctrl-s")
        self.wait_text("EDITOR SAVED", start=start)
        self.screenshot("compiler-editor")
        self.key("esc")


def exercise(vm, binary):
    source = binary + ".c"
    vm.shell("programs", "/bin/cc")
    vm.native(f"cc {source} {binary}", "cc: cannot read source", 1)
    vm.shell("run " + binary, "VibeFS program not found or not a file.")
    vm.edit(source, DEMO.read_text())
    vm.shell("run " + source, "Expected a static ELF64 x86-64 executable")
    vm.native(f"cc {source} /{Path(binary).name}", "cc: output must be under /home/user", 1)
    vm.native(f"cc {source} {binary}", "cc: wrote " + binary)
    vm.native(f"run file {binary}", binary + ": ELF64 x86-64 executable")
    vm.native(f"run {binary}", DEMO_OUTPUT)
    vm.screenshot("compiler-demo")
    outside = Path(binary).name
    vm.shell(f"cp {binary} /{outside}", "OK")
    vm.shell(f"run /home/user/../../{outside}", "VibeFS programs must be under /home/user.")

    # Preserve the original program while exercising rejected input and the
    # compiler's create-only output policy with a different source file.
    scratch = binary + "-tmp"
    test = scratch + ".c"
    vm.shell(f"write {test} 'int main(void){{int x=;}}'", "OK")
    vm.shell(f"run {test}", "Truncated ELF64 header")
    vm.native(f"cc {test} {scratch}", "cc: line 1:", 1)
    vm.native(f"run file {scratch}", scratch + ": cannot read", 1)
    vm.shell(f"write {test} 'int main(void){{int x=0;return 5/x;}}'", "OK")
    vm.native(f"cc {test} {binary}", "cc: output already exists", 1)
    vm.native(f"run cc {test} {scratch}", "cc: wrote " + scratch)
    vm.native(f"run {scratch}", "ELF64: started " + scratch, 70)
    vm.shell("rm " + scratch, "OK")

    # A user-created CPU loop must remain interruptible from Terminal.
    vm.shell(f"write {test} 'int main(void){{while(1){{}}return 0;}}'", "OK")
    vm.native(f"cc {test} {scratch}", "cc: wrote " + scratch)
    vm.shell("run " + scratch, "ELF64: started " + scratch)
    vm.shell("stop", "ELF64: cancelled")
    # VibeFS path lookup is case insensitive, unlike the AppFS index.
    vm.native("run " + binary.upper(), DEMO_OUTPUT)
    vm.screenshot("compiler-recovery")
    if "KERNEL FAULT" in vm.log():
        raise AssertionError(vm.log())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/cc-test")
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    guest = dict(memory=256, snapshot=False, qemu="qemu-system-x86_64",
                 cpu="host" if args.accel == "kvm" else "max", extra_args=["-accel", args.accel])
    with tempfile.TemporaryDirectory(prefix="vibecc-") as work:
        # Only the disposable copy sees guest writes. A second boot verifies
        # that a compiled program persists without an in-memory compiler.
        disk = shutil.copyfile(args.image, Path(work) / "test.img")
        binary = "/home/user/demo-" + secrets.token_hex(3)
        with CompilerVM(disk, args.output, name="compiler", **guest) as vm:
            exercise(vm, binary)
        with CompilerVM(disk, args.output, name="compiler-reboot", **guest) as vm:
            vm.native("run " + binary, DEMO_OUTPUT)
            vm.screenshot("compiler-reboot")
    print(f"PASS ({args.accel}) VibeOS editor, C compilation, ELF64 execution, diagnostics, "
          f"cancellation, recovery and reboot. Evidence in {args.output}")


if __name__ == "__main__":
    main()
