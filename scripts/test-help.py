#!/usr/bin/env python3
"""Exercise the offline Help viewer on a disposable QEMU snapshot."""
import argparse
import os
from pathlib import Path
import re
import runpy
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/test-help")
    parser.add_argument("--tcg", action="store_true", help="use software CPU emulation")
    args = parser.parse_args()
    accel = not args.tcg and os.access("/dev/kvm", os.R_OK | os.W_OK)
    with VM(args.image, args.output, name="help", memory=256, qemu="qemu-system-x86_64",
            cpu="host" if accel else "max", extra_args=("-accel", "kvm" if accel else "tcg",
                                                        "-nic", "none")) as vm:
        width, height = map(int, re.search(r"Graphics (\d+)x(\d+)", vm.log()).groups())
        left = (width - min(width - 16, 960)) // 2
        top = (height - min(height - 92, 680)) // 2

        def frame(name, *colors):
            data = vm.screenshot(name).read_bytes().split(b"\n", 3)[3]
            assert len(data) == width * height * 3
            for color in colors:
                assert data.count(bytes.fromhex(color)) > 60, (name, color, vm.log()[-300:])
            # Compare the article only, excluding desktop clock and animation.
            return b"".join(data[3 * (y * width + left + 3):3 * (y * width + width - left - 12)]
                            for y in range(top + 72, height - top - 36))

        def click(x, y):
            pointer(vm, left + x, top + y, width, height, True)
            pointer(vm, left + x, top + y, width, height, False)
            pointer(vm, width - 2, height - 2, width, height)

        pointer(vm, width - 2, height - 2, width, height)
        vm.key("ctrl-alt-h")
        vm.wait_text("Help: loaded ", 10)
        assert re.search(r"Help: loaded (?:1[89]|[2-9]\d) chapters", vm.log()), vm.log()
        welcome = frame("welcome", "15364e")
        vm.key("ctrl-h")
        contents = frame("contents", "dff3f5")
        assert welcome != contents
        vm.key("esc")
        vm.key("ctrl-f")
        vm.text("browser", enter=False)
        results = frame("results", "dff3f5", "ffe29d")
        vm.key("ret")
        page = frame("chapter", "ffe29d")
        assert page != welcome and page != results
        vm.key("left")
        assert frame("back") == results
        vm.key("right")
        assert frame("forward") == page
        vm.key("end")
        assert frame("end") != page
        vm.key("home")
        assert frame("home") == page
        if "with wheel" in vm.log():
            pointer(vm, width // 2 + 40, height // 2, width, height)
            for down in (True, False):
                vm.command("input-send-event", {"events": [
                    {"type": "btn", "data": {"button": "wheel-down", "down": down}}
                ]})
            time.sleep(.4)
            pointer(vm, width - 2, height - 2, width, height)
            assert frame("wheel") != page
            vm.key("home")
            assert frame("wheel-home") == page
        vm.key("ctrl-c")
        frame("copied")
        click(98, 43)
        assert frame("clicked-contents") == contents
        # First chapter. On smaller displays Help switches to a single pane.
        click(320 if width >= 676 else 80, 115)
        assert frame("clicked-chapter") == welcome
        vm.key("tab")
        frame("focused-link", "c7e6ff")
        vm.key("ret")
        assert frame("followed-link") != welcome
        vm.key("alt-f4")
        vm.shell("helpapp")
        frame("reopened", "15364e")
        assert "KERNEL FAULT" not in vm.log()
    print("PASS offline Help, search, chapter history, scrolling, mouse and keyboard links")


if __name__ == "__main__":
    main()
