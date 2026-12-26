#!/usr/bin/env python3
"""Verify the SVGA II FIFO and pixels on isolated QEMU snapshot disks."""
import argparse
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import tempfile
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def capture(vm, label):
    # Compare the monitor output against the kernel's committed XRGB frame.
    # Cursor pixels alone bypass the shadow. No pointer events in this test.
    time.sleep(.3)
    for attempt in range(3):
        vm.command("stop")
        try:
            path = vm.output / (label + ".ppm")
            vm.command("screendump", {"filename": str(path)})
            magic, size, depth, pixels = path.read_bytes().split(b"\n", 3)
            width, height = map(int, size.split())
            assert magic == b"P6" and depth == b"255" and len(pixels) == width * height * 3
            shadow = Path(vm.tmp.name) / "shadow.raw"
            vm.command("pmemsave", {"val": 0x01000000, "size": width * height * 4,
                                     "filename": str(shadow)})
            data = shadow.read_bytes()
        finally:
            vm.command("cont")
        rgb = bytearray(len(pixels))
        rgb[0::3], rgb[1::3], rgb[2::3] = data[2::4], data[1::4], data[0::4]
        for row in range(height // 2 - 16, height // 2 + 20):
            start = (width * row + width // 2 - 16) * 3
            rgb[start:start + 96] = pixels[start:start + 96]
        if rgb == pixels:
            return width, height, pixels
        # A pause can coincide with a redraw or a console mode change.
        if attempt < 2:
            time.sleep(.15)
    count = sum(a != b for a, b in zip(rgb, pixels))
    raise AssertionError(f"{label}: {count} RGB bytes differ from the composed image")


def run(disk, output, adapter):
    with VM(disk, output, name=adapter, vga=adapter, memory=256,
            extra_args=["-rtc", "base=2026-01-01T10:10:00"]) as vm:
        vm.wait_text("Desktop ready")
        width, height, _ = capture(vm, adapter + "-boot")
        vm.shell("edit /home/user/notes.txt")
        vm.key("f5", .25)
        if adapter == "vmware":
            vm.wait_text("SVGA II FIFO: UPDATE RECT_COPY")
            # Repaint a large, uniform document, interleaved with wallpaper,
            # until enough data has been sent to wrap QEMU's 64 KiB FIFO.
            cycles = max(5, 4500000 // ((width - 128) * (height - 192)))
            for _ in range(cycles):
                vm.key("f11", .2)
                vm.key("f11", .2)
        _, _, pixels = capture(vm, adapter + "-editor")
        if adapter == "vmware":
            vm.key("esc")
            vm.shell("video", "SVGA II 2D FIFO updates:")
            match = re.search(r"updates: (\d+), tile copies: (\d+), wraps: (\d+)", vm.log())
            updates, copies, wraps = map(int, match.groups())
            assert min(updates, copies, wraps) > 0, match.group()
            print("SVGA II", match.group())
            vm.shell("display")
            vm.key("ret")
            vm.key("tab")
            vm.key("ret")
            vm.wait_text("Display mode ")
            new_width, new_height, _ = capture(vm, "vmware-preview")
            assert (width, height) != (new_width, new_height)
            offset = len(vm.log())
            vm.key("esc")
            vm.wait_text(f"Display mode {width}x{height}", start=offset)
            assert capture(vm, "vmware-reverted")[:2] == (width, height)
            assert vm.log().count("SVGA II FIFO: UPDATE RECT_COPY") >= 3
            assert "FIFO stalled" not in vm.log()
        assert "KERNEL FAULT" not in vm.log()
        # The maximized editor body is independent of adapter status and time.
        return width, height, pixels[120 * width * 3:-100 * width * 3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/svga-test"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vibe-svga-") as folder:
        # Workstation-specific extended FIFO behavior needs a device model.
        harness = Path(folder) / "svga-check"
        source = Path(__file__).resolve().parents[1] / "tests" / "svga-check.c"
        subprocess.run(["gcc", "-m32", "-Os", "-ffreestanding", "-fno-builtin",
                        "-fno-pie", "-no-pie", "-nostdlib", "-fno-stack-protector",
                        source, "-o", harness], check=True)
        subprocess.run([harness], check=True, timeout=5)
        print("PASS: simulated extended FIFO fences, partial drain and timeout recovery")
        disk = Path(folder) / "vibeos.img"
        shutil.copyfile(args.image, disk)
        with disk.open("r+b") as stream:
            stream.seek(2048 * 512)
            stream.write(bytes(9 * 512))
        reference = run(disk, args.output, "std")
        actual = run(disk, args.output, "vmware")
        assert actual == reference, "Editor pixels differ between SVGA and standard VGA"
    print("PASS: SVGA II copies, FIFO wrap, exact scanout, display preview and rollback")


if __name__ == "__main__":
    main()
