#!/usr/bin/env python3
"""Compile a graphical VibeCC app in the guest and exercise its live canvas."""

import argparse
import os
from pathlib import Path
import runpy
import secrets

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]


def screenshot(vm, name):
    magic, size, depth, pixels = vm.screenshot(name).read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    assert magic == b"P6" and depth == b"255" and len(pixels) == width * height * 3
    return width, height, pixels


def exercise(vm):
    binary = "/home/user/palette-" + secrets.token_hex(3)
    vm.shell("cc /share/palette.c " + binary, "cc: wrote " + binary)
    vm.wait_text("ELF64: exit 0")
    start = len(vm.log())
    vm.shell("run " + binary, "ELF64: started " + binary)
    vm.wait_text("Canvas: 640x360", start=start)
    vm.wait_text("absolute pointer enabled")
    width, height, pixels = screenshot(vm, "canvas")
    pointer(vm, width - 2, height - 2, width, height)

    # The first row is a single solid color. Locate the actual app in the
    # screenshot so the pointer test also works after scaling or centering.
    bg = bytes.fromhex("111b30")
    first = pixels.find(bg * 128)
    assert first >= 0 and first % 3 == 0, "Canvas background missing"
    top, left = divmod(first // 3, width)
    w = 0
    while left + w < width and pixels[first + 3 * w:first + 3 * w + 3] == bg:
        w += 1
    h = w * 360 // 640
    assert 200 <= w <= 640 and top + h <= height, (left, top, w, h)

    def frame(name, sea):
        _, _, data = screenshot(vm, name)
        # Compare only the interior of the application, excluding the
        # desktop clock, changing taskbar and any window border.
        panel = b"".join(data[3 * (y * width + left + 1):3 * (y * width + left + w - 1)]
                         for y in range(top + 1, top + h - 1))
        assert panel.count(bytes.fromhex(sea)) > w * h // 12, (name, vm.log()[-400:])
        return panel

    ember = frame("ember", "d85f54")
    assert frame("moving", "d85f54") != ember, "The ripples did not animate"
    vm.key("spc")
    still = frame("paused", "d85f54")
    assert frame("still", "d85f54") == still, "Space did not pause the scene"
    vm.key("3")
    frame("iris", "935abb")
    # Click the second card while paused. It must still accept input.
    for down in (True, False):
        pointer(vm, left + 243 * w // 640, top + 312 * h // 360, width, height, down)
    pointer(vm, width - 2, height - 2, width, height)
    frame("lagoon", "087d86")
    vm.key("4")
    vm.key("spc")
    dusk = frame("dusk", "245194")
    assert frame("resumed", "245194") != dusk, "Space did not resume the scene"
    start = len(vm.log())
    vm.key("q")
    vm.wait_text("ELF64: exit 0", start=start)
    vm.shell("echo canvas-ok", "\ncanvas-ok\n")
    vm.shell("run " + binary, "Canvas: 640x360")
    start = len(vm.log())
    vm.key("esc")
    vm.wait_text("ELF64: cancelled", start=start)
    vm.shell("echo restored", "\nrestored\n")
    for error in ("KERNEL FAULT", "ELF64: fault", "ELF64: timed out"):
        assert error not in vm.log(), vm.log()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/test-canvas-guest")
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    with VM(args.image, args.output, name="palette", memory=256,
            qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
            extra_args=["-accel", args.accel, "-nic", "none"]) as vm:
        exercise(vm)
    print(f"PASS ({args.accel}) in-guest graphical build, animation, pause, palette keys, "
          f"mouse selection, exit and cancellation. Evidence in {args.output}")


if __name__ == "__main__":
    main()
