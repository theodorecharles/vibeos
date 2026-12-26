#!/usr/bin/env python3
"""Exercise the Vibe language, native app launches and Orbit on a private disk."""

import argparse
import os
from pathlib import Path
import runpy
import secrets
import shutil
import tempfile

CompilerVM = runpy.run_path(str(Path(__file__).with_name("test-vibecc.py")))["CompilerVM"]
graphics = runpy.run_path(str(Path(__file__).with_name("test-canvas.py")))
screenshot, pointer = graphics["screenshot"], graphics["pointer"]


def compiler(vm, name):
    app = "/home/user/" + name
    source = app + ".vibe"
    vm.native("vibe help", "Vibe 0.1")
    vm.native("vibe init " + name, "vibe: created " + source)
    vm.native("vibe init " + name, "vibe:", 1)
    vm.native("vibe check " + source, "vibe: check passed")
    vm.native("vibe build " + source, "vibe: wrote " + app)
    vm.native("vibe build " + source, "vibe:", 1)
    vm.native("run file " + app, app + ": ELF64 x86-64 executable")
    vm.native("run " + app, "Hello from VibeOS!")
    vm.screenshot("vibe-hello")

    # Diagnostics, runtime traps and successful in-memory execution all use
    # the same pathname. None of these commands should create an executable.
    scratch = app + "x"
    test = scratch + ".vibe"
    invalid = 'fn main(){let a=Buffer::new(2);let b=a;println!("{}",a.len());}'
    vm.shell(f"write {test} '{invalid}'", "OK")
    vm.native("vibe check " + test, "vibe: line 1:", 1)
    trap = 'fn main(){let a=Buffer::new(2);println!("{}",a.get(2));}'
    vm.shell(f"write {test} '{trap}'", "OK")
    vm.native("vibe run " + test, "vibe: runtime error: Buffer index out of bounds", 70)
    valid = 'fn main(){let n=6;println!("{} {}",n*n,n>3);}'
    vm.shell(f"write {test} '{valid}'", "OK")
    vm.native("vibe run " + test, "36 true")
    vm.native("run file " + scratch, scratch + ": cannot read", 1)
    vm.screenshot("vibe-diagnostics")


def orbit(vm, binary):
    vm.native("vibe check /share/orbit.vibe", "vibe: check passed")
    vm.native("vibe build /share/orbit.vibe " + binary, "vibe: wrote " + binary)
    start = len(vm.log())
    vm.shell("vibe run /share/orbit.vibe", "vibe: running")
    vm.wait_text("Canvas: 640x360", start=start)
    vm.wait_text("absolute pointer enabled")
    width, height, pixels = screenshot(vm, "orbit")
    pointer(vm, width - 2, height - 2, width, height)

    # The sky fills the first 405 columns. Locate it from pixels so mouse
    # targeting works regardless of Terminal placement or display scaling.
    bg = bytes.fromhex("091327")
    first = pixels.find(bg * 96)
    assert first >= 0 and first % 3 == 0, "Orbit canvas did not appear"
    top, left = divmod(first // 3, width)
    last = pixels.find(bytes.fromhex("111c32") * 48, first)
    assert last > first and last // 3 // width == top
    sky_width = (last - first) // 3
    panel_height = sky_width * 360 // 406
    assert left + sky_width <= width and top + panel_height <= height

    def frame(label, color):
        _, _, data = screenshot(vm, label)
        # Compare only the orbital system, excluding desktop animations.
        view = b"".join(data[3 * (y * width + left + 1):3 * (y * width + left + sky_width - 2)]
                        for y in range(top + 1, top + panel_height - 1))
        assert view.count(bytes.fromhex(color)) > sky_width * panel_height // 2, label
        return view

    def click(x, y):
        for down in (True, False):
            pointer(vm, left + x * sky_width // 406, top + y * panel_height // 360,
                    width, height, down)
        pointer(vm, width - 2, height - 2, width, height)

    def speed_label(name):
        _, _, data = screenshot(vm, name)
        x0 = left + 578 * sky_width // 406
        x1 = left + 606 * sky_width // 406
        y0 = top + 229 * panel_height // 360
        y1 = top + 252 * panel_height // 360
        return b"".join(data[3 * (y * width + x0):3 * (y * width + x1)]
                        for y in range(y0, y1))

    solar = frame("solar", "091327")
    assert frame("moving", "091327") != solar, "Planets did not move"
    vm.key("spc")
    paused = frame("paused", "091327")
    assert frame("still", "091327") == paused, "Pause did not stop the animation"
    click(503, 145)
    frame("aurora", "06232c")
    vm.key("3")
    frame("violet", "1b1236")
    normal = speed_label("normal")
    vm.key("s")
    fast = speed_label("fast")
    click(503, 240)
    fastest = speed_label("fastest")
    assert len({normal, fast, fastest}) == 3, "Speed controls did not update their label"
    click(503, 281)
    resumed = frame("running", "1b1236")
    assert frame("resumed", "1b1236") != resumed, "Mouse resume did not restart the animation"
    start = len(vm.log())
    vm.key("q")
    vm.wait_text("ELF64: exit 0", start=start)
    vm.shell("echo orbit-ok", "\norbit-ok\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/test-vibe-guest")
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    guest = dict(memory=256, snapshot=False, qemu="qemu-system-x86_64",
                 cpu="host" if args.accel == "kvm" else "max",
                 extra_args=["-accel", args.accel, "-nic", "none"])
    with tempfile.TemporaryDirectory(prefix="vibe-lang-") as work:
        disk = shutil.copyfile(args.image, Path(work) / "test.img")
        name = "v" + secrets.token_hex(3)
        app = "/home/user/" + name
        binary = app + "orbit"
        with CompilerVM(disk, args.output, name="vibe", **guest) as vm:
            compiler(vm, name)
            orbit(vm, binary)
            assert "KERNEL FAULT" not in vm.log(), vm.log()

        # Boot the same disposable disk and launch without recompiling.
        with CompilerVM(disk, args.output, name="vibe-reboot", **guest) as vm:
            vm.native("run " + app, "Hello from VibeOS!")
            vm.native("vibe check " + app + ".vibe", "vibe: check passed")
            vm.shell("run " + binary, "Canvas: 640x360")
            vm.screenshot("orbit-reboot")
            start = len(vm.log())
            vm.key("esc")
            vm.wait_text("ELF64: cancelled", start=start)
            vm.shell("echo restored", "\nrestored\n")
            assert "KERNEL FAULT" not in vm.log(), vm.log()
    print(f"PASS ({args.accel}) Vibe init, check, build, run, diagnostics, runtime bounds, "
          f"Orbit graphics, input and persistence. Evidence in {args.output}")


if __name__ == "__main__":
    main()
