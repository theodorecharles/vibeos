#!/usr/bin/env python3
"""Exercise native VibeOS sign-in and lock screens using a private disk copy."""
import argparse
from pathlib import Path
import runpy
import shutil
import tempfile
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]

# Test credentials are used only inside a new TemporaryDirectory.
PRIMARY, OTHER = "Sunny.Day_8", "Grey+Sky12"
NOTE = "/home/user/private.txt"


def submit(vm, image):
    """Click the wide turquoise submit button in the lower half of the screen."""
    magic, dimensions, depth, data = image.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    assert magic == b"P6" and depth == b"255"
    rows = []
    for y in range(height // 2, height):
        x = width // 2 - 110
        row = data[(y * width + x) * 3:(y * width + x + 220) * 3]
        count = sum(r < 162 and g > 192 and b > 207 for r, g, b in zip(row[::3], row[1::3], row[2::3]))
        if count > 176:
            rows.append(y)
    assert len(rows) > 9, "No visible submit button"
    for down in (True, False):
        pointer(vm, width // 2, rows[len(rows) // 2], width, height, down)


def accepted(vm, start=0, desktop=False):
    vm.wait_text("Login: welcome", 30, start=start)
    if desktop:
        vm.wait_text("Desktop ready", 20, start=start)
    assert "KERNEL FAULT" not in vm.log()
    assert all(secret not in vm.log() for secret in [PRIMARY, OTHER])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", type=Path, default=Path("build/vibeos.img"))
    parser.add_argument("--output", type=Path, default=Path("build/login-test"))
    parser.add_argument("--accel", choices=["kvm", "tcg"], default="kvm" if Path("/dev/kvm").exists() else "tcg")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vibe-login-") as tmp:
        disk = Path(tmp) / "login.img"
        shutil.copyfile(args.image, disk)

        def boot(name):
            return VM(disk, args.output, name=name, login=False, snapshot=False,
                      qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
                      memory=512, extra_args=["-accel", args.accel, "-nic", "none"])

        with boot("setup") as vm:
            vm.wait_text("Login: create account")
            vm.screenshot("welcome")
            assert "Desktop ready" not in vm.log()
            vm.text("Nova")
            vm.text(PRIMARY)
            vm.text("mismatch")
            vm.screenshot("mismatch")
            assert "Login: welcome" not in vm.log()
            vm.text(PRIMARY, enter=False)
            submit(vm, vm.screenshot("create"))
            accepted(vm, desktop=True)
            vm.shell("whoami", "Nova")
            vm.shell(f"write {NOTE} private1", "OK")
            vm.shell("adduser", "Login: create account")
            vm.key("esc")
            vm.shell("whoami", "Nova")
            vm.shell("adduser", "Login: create account")
            start = len(vm.log())
            vm.text("Morgan")
            vm.text(OTHER)
            vm.text(OTHER)
            accepted(vm, start)
            vm.shell("lock", "Login: password")
            vm.screenshot("locked")
            start = len(vm.log())
            # A locked desktop must not let another account take over.
            vm.key("down")
            vm.text(OTHER)
            vm.wait_text("Login: access denied", 30, start=start)
            vm.screenshot("denied")
            assert "Login: welcome" not in vm.log()[start:]
            time.sleep(1.1)
            vm.text(PRIMARY)
            accepted(vm, start)
            vm.shell(f"cat {NOTE}", "private1")

        with boot("secondary") as vm:
            vm.wait_text("Login: password")
            assert "Desktop ready" not in vm.log()
            vm.key("down")
            vm.screenshot("switch-user")
            vm.text(OTHER)
            accepted(vm, desktop=True)
            vm.shell("whoami", "Morgan")
            start = len(vm.log())
            vm.shell(f"cat {NOTE}", "NOT FOUND")
            assert "private1" not in vm.log()[start:]
            vm.shell(f"write {NOTE} private2", "OK")
            vm.shell(f"cat {NOTE}", "private2")

        with boot("restart") as vm:
            vm.wait_text("Login: password")
            vm.screenshot("sign-in")
            vm.text(PRIMARY)
            accepted(vm, desktop=True)
            vm.shell("whoami", "Nova")
            start = len(vm.log())
            vm.shell(f"cat {NOTE}", "private1")
            assert "private2" not in vm.log()[start:]
    print("PASS: native account setup, confirmation, mouse submit, lock, incorrect password,"
          " unlock, restart, account selection and separate persistent files")


if __name__ == "__main__":
    main()
