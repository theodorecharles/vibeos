#!/usr/bin/env python3
"""Exercise the complete accelerated VibeOS image on a private SDL display."""

import argparse
from pathlib import Path
import re
import runpy
import subprocess
import time

gfx = runpy.run_path(str(Path(__file__).with_name("test-graphics.py")))
VM = gfx["VM"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/accelerated/screenshots"))
    parser.add_argument("--rendernode", default="/dev/dri/renderD128")
    args = parser.parse_args()
    with gfx["screen"](args, "sdl", args.output) as (display, options, env, scanout):
        extra = ["-accel", "kvm", "-device", "virtio-vga-gl", "-nic", "user,model=e1000",
                 "-audiodev", "none,id=vibe", "-device", "intel-hda",
                 "-device", "hda-output,audiodev=vibe", *options]
        with VM(args.image, args.output, name="desktop", qemu="qemu-system-x86_64",
                cpu="host", extra_args=extra, vga="none", memory=512, display=display, env=env) as vm:
            vm.wait_text("GPU: VirGL active", 20)
            vm.wait_text("ELF64: 2 slots")
            vm.wait_text("GPU: per-window textures ready")
            size = tuple(map(int, re.search(r"Graphics (\d+)x(\d+)", vm.log()).groups()))

            def capture(name, delay=.25):
                time.sleep(delay)
                path = vm.output / (name + ".ppm")
                frame = gfx["capture"](scanout, size, path)
                subprocess.run(["magick", path, path.with_suffix(".png")], check=True)
                return frame

            desktop = capture("desktop")
            vm.key("f1")
            menu = capture("launcher")
            assert gfx["changed"](desktop, menu, size, launcher=True) > .10
            vm.key("esc")
            vm.shell("browser about:vibeos", ", 2 links")
            vm.key("tab")
            page = capture("libweb")
            assert gfx["changed"](desktop, page, size) > .10
            vm.key("ctrl-alt-right", .115)
            turn = capture("workspace-turn", 0)
            assert gfx["changed"](turn, page, size) > .05
            capture("workspace", .45)
            vm.key("ctrl-alt-left", .45)
            vm.key("esc")
            vm.shell("screenshot")
            vm.shell("display")
            start = len(vm.log())
            vm.key("ret")
            vm.key("tab")
            vm.key("ret")
            vm.wait_text("Display mode ", start=start)
            vm.key("esc", .45)
            vm.wait_text("Display mode %dx%d" % size, start=start)
            vm.shell("echo desktop-ok", "\ndesktop-ok\n")
            capture("restored")
            assert "VGA fallback" not in vm.log() and "KERNEL FAULT" not in vm.log()
            assert vm.log().count("GPU: per-window textures ready") >= 3
        assert vm.process.returncode == 0, vm.process.returncode
    print("PASS VirGL desktop, launcher, isolated LibWeb guide, workspace turn, display preview and rollback")


if __name__ == "__main__":
    main()
