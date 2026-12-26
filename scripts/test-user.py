#!/usr/bin/env python3
"""Exercise VibeOS ELF64 applications on a disposable QEMU snapshot."""

import argparse
import os
from pathlib import Path
import runpy
import secrets

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def program(vm, command, *expected, result="exit 0"):
    start = len(vm.log())
    vm.shell("run " + command)
    vm.wait_text("ELF64: " + result + "\n", seconds=20, start=start)
    log = vm.log()[start:]
    for text in expected:
        if text not in log:
            raise AssertionError(f"{command!r} missing {text!r} in guest output\n{log}")


def exercise(vm):
    vm.shell("programs", "probe")
    # The snapshot includes the original disk's files. Use fresh names even
    # though the snapshot will be discarded automatically when QEMU exits.
    suffix = secrets.token_hex(3)
    note = "/note-" + suffix
    binary = "/home/user/probe-" + suffix
    vm.shell(f'write {note} "one two\\nthree"', "OK")
    program(vm, "wc " + note, "1 3 13 " + note)
    program(vm, f"wc {note} {note}", "2 6 26 total")
    program(vm, "wc /missing-" + suffix, "wc: cannot read", result="exit 1")
    program(vm, "file /bin/wc " + note, "/bin/wc: ELF64 x86-64 executable",
            note + ": text, 13 bytes")
    program(vm, "probe " + binary, "file round trip passed", "memory and syscalls passed")
    program(vm, "file " + binary, binary + ": binary data, 8193 bytes")
    vm.screenshot("native-apps")
    queued = "".join(ch * 31 + "\n" for ch in "ABCDEFGHI")
    program(vm, "probe -o", queued + "probe: stack, memory and syscalls passed")
    for diagnostic in ("fault", "fault write", "fault x"):
        program(vm, diagnostic, result="fault 14")
    # A program that never voluntarily returns must still yield to the
    # desktop. Its timeout must leave both user and kernel services usable.
    offset = len(vm.log())
    vm.shell("run spin", "ELF64: started /bin/spin")
    response = "\nstill-responsive\n"
    vm.shell("echo still-responsive", response)
    vm.wait_text("ELF64: timed out", seconds=20, start=offset)
    log = vm.log()[offset:]
    if log.index(response) > log.index("ELF64: timed out"):
        raise AssertionError("the shell stalled during a CPU-bound program")
    program(vm, "probe", "memory and syscalls passed")
    program(vm, "wc " + note, "1 3 13 " + note)
    vm.shell("cat " + note, "one two\nthree")
    vm.shell("run spin", "ELF64: started /bin/spin")
    vm.shell("stop", "ELF64: cancelled")
    # The 32-bit worker has its own paging, IDT and TSS. Check the complete
    # round trip after the desktop has just left a 64-bit address space.
    vm.shell("jobcheck bounds", "Job stopped: access denied")
    vm.shell("jobcheck fault", "Job stopped: invalid instruction (vector 6")
    vm.shell("analyze " + note, "13 bytes, 3 words, 1 newline")
    program(vm, "probe", "memory and syscalls passed")
    vm.screenshot("isolation")
    if "KERNEL FAULT" in vm.log():
        raise AssertionError(vm.log())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/test-user")
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    with VM(args.image, args.output, name="x64-" + args.accel, memory=256,
            qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
            extra_args=["-accel", args.accel]) as vm:
        exercise(vm)
    print(f"PASS ({args.accel}): ELF64 C/C++, argv, AppFS, VibeFS, syscall validation, "
          f"page protections, preemption and recovery. Evidence in {args.output}")


if __name__ == "__main__":
    main()
