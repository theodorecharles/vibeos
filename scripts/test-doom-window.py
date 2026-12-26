#!/usr/bin/env python3
"""Switch, resize, pause and close live DOOM inside the desktop compositor."""
import argparse
from pathlib import Path
import runpy
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]


def run(image, output):
    with VM(image, output, name="game-window", extra_args=[
            "-machine", "pc,vmport=on", "-device", "intel-hda",
            "-device", "hda-output,audiodev=audio", "-audiodev", "none,id=audio"]) as vm:
        vm.shell("doom", "DOOM active")
        vm.key("f11", .8)
        vm.wait_text("DOOM windowed")
        with vm.screenshot("window-title").open("rb") as frame:
            assert frame.readline().strip() == b"P6"
            width, height = map(int, frame.readline().split())
        vm.key("esc", .3); vm.key("ret", .3); vm.key("ret", 1.5)
        before = vm.screenshot("window-before").read_bytes()
        vm.key("up", .9, 550); vm.key("ctrl", .4, 220)
        after = vm.screenshot("window-play").read_bytes()
        assert before != after, "Focused game stopped painting"

        # Drag the bottom-right resize grip. The game pauses during resize
        # and resumes from its existing map once the button is released.
        assert "vmmouse absolute pointer enabled" in vm.log()
        ww, wh = min(width, 650), min(height - 76, 450)
        wx, wy = min(width // 7, width - ww), min(56, height - 38 - wh)
        corner_x, corner_y = wx + ww - 4, wy + wh - 4
        offset = len(vm.log())
        pointer(vm, corner_x, corner_y, width, height)
        pointer(vm, corner_x, corner_y, width, height, True)
        pointer(vm, corner_x - 40, corner_y - 23, width, height)
        pointer(vm, corner_x - 40, corner_y - 23, width, height, False)
        vm.wait_text("DOOM window resumed", start=offset)
        vm.screenshot("window-resized")
        offset = len(vm.log()); vm.key("alt-tab", .5)
        vm.wait_text("DOOM window paused", start=offset)
        vm.shell("echo retained-focus", "\nretained-focus\n")
        vm.shell("sound mute", "(muted)")
        offset = len(vm.log()); vm.key("alt-tab", .6)
        vm.wait_text("DOOM window resumed", start=offset)
        vm.key("f11", .8); vm.wait_text("DOOM fullscreen")
        vm.screenshot("game-fullscreen")
        vm.key("f12", .5); vm.wait_text("DOOM suspended")
        vm.shell("echo fullscreen-return", "\nfullscreen-return\n")
        vm.shell("doom window", "DOOM active")
        # F12 from a window minimizes it without discarding its current map.
        offset = len(vm.log()); vm.key("f12", .4)
        vm.wait_text("DOOM suspended", start=offset)
        vm.shell("sound unmute", "%")
        vm.shell("doom window", "DOOM active")
        vm.key("alt-f4", .4); vm.key("n", .3)
        vm.key("alt-f4", .4); vm.key("y", .4)
        vm.wait_text("DOOM closed.")
        vm.shell("free", "DOOM heap used / reserved KiB: 0 / 65536")
        vm.shell("doom window", "DOOM active")
        vm.key("f12", .4)
        vm.shell("echo window-relaunch-ok", "\nwindow-relaunch-ok\n")
        assert "KERNEL FAULT" not in vm.log()
    print("PASS: live gameplay, pointer resize, focus pause/resume, mute, F11 fullscreen, "
          "minimize, canceled close, confirmed quit, fresh launch and return to work")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/game-window-test")
    args = parser.parse_args()
    run(args.image, args.output)
