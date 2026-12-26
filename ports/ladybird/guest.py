#!/usr/bin/env python3
"""Run the freestanding LibWeb HTML reader inside VibeOS on a disposable disk snapshot."""
import argparse
import os
from pathlib import Path
import runpy
import secrets

scripts = Path(__file__).resolve().parents[2] / "scripts"
user = runpy.run_path(str(scripts / "test-user.py"))
VM, program = user["VM"], user["program"]


def exercise(vm):
    vm.wait_text("ELF64: ready")
    vm.shell("programs", "/bin/lady")
    program(vm, "lady", "Ladybird LibWeb HTML parser", "VibeOS & LibWeb are reading this page.")
    path = "/home/user/" + secrets.token_hex(3) + ".html"
    program(vm, "lady " + path, "Unable to open HTML file.", result="exit 1")
    # VibeFS through the normal editor/shell path. Include foster parenting,
    # implicit end tags, an entity, and text that must not appear in output.
    vm.shell(f'write {path} "<table><tr><td>one<td>two</tr>first &amp; foremost</table>"', "OK")
    vm.shell(f'append {path} "<script>absent</script><p style=text-transform:uppercase>last"', "OK")
    start = len(vm.log())
    program(vm, "lady " + path, "first & foremost\none two\nLAST\n")
    log = vm.log()[start:]
    assert "absent" not in log and "<table>" not in log, log
    vm.screenshot("libweb-file")
    assert "KERNEL FAULT" not in vm.log(), vm.log()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    output = args.output or args.image.parent / "test-lady" / args.accel
    with VM(args.image, output, name="lady-" + args.accel, memory=256,
            qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
            extra_args=["-accel", args.accel]) as vm:
        exercise(vm)
    print(f"PASS ({args.accel}) native LibWeb ELF64, file errors, HTML5 table construction and VibeFS")


if __name__ == "__main__":
    main()
