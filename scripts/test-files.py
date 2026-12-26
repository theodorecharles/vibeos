#!/usr/bin/env python3
"""Verify file operations, images and trash recovery across two QEMU boots."""
import argparse
from pathlib import Path
import runpy
import shutil
import tempfile

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def field(vm, shortcut, name):
    vm.key(shortcut)
    vm.text(name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/files-test")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vibe-files-") as tmp:
        disk = Path(tmp) / "work.img"
        shutil.copyfile(args.image, disk)
        with VM(disk, args.output, name="files", snapshot=False) as vm:
            vm.shell("mkdir /file-check")
            vm.shell("open /file-check")
            field(vm, "ctrl-shift-n", "drafts")
            vm.key("ret")  # Enter the new folder.
            field(vm, "ctrl-n", "memo")
            vm.key("ret")
            vm.text("original text", enter=False)
            vm.key("ctrl-s")
            vm.wait_text("EDITOR SAVED")
            vm.key("esc")
            vm.shell("open /file-check/drafts")
            field(vm, "ctrl-r", "report")
            field(vm, "ctrl-n", "taken")
            field(vm, "ctrl-f", "report")
            field(vm, "ctrl-r", "taken")  # Conflict keeps the form open.
            vm.screenshot("name-conflict")
            vm.key("esc")
            vm.key("ctrl-c")
            vm.key("backspace")  # Parent.
            vm.key("ctrl-v")
            vm.key("esc")
            vm.shell("cat /file-check/report", "original text")
            vm.shell("open /file-check/drafts")
            field(vm, "ctrl-f", "report")
            vm.key("delete")
            vm.key("alt-t")
            field(vm, "ctrl-f", "report")
            vm.screenshot("trash-before-restart")
            vm.key("esc")  # Clear filter.
            vm.key("esc")  # Return to Terminal.
            vm.shell("cat /Trash/report", "original text")
            vm.shell("screenshot", "Saved /Screenshots/")
            log = vm.log().rsplit("Saved /Screenshots/", 1)[1]
            capture = "/Screenshots/" + log.split(" ", 1)[0]
            vm.shell("open " + capture)
            fit = vm.screenshot("image-fit").read_bytes()
            vm.key("2")
            zoom = vm.screenshot("image-zoom").read_bytes()
            assert sum(a != b for a, b in zip(fit, zoom)) > 2400, "Viewer did not change scale"
            vm.key("esc")
            vm.key("esc")
            vm.shell("reboot")
            vm.process.wait(timeout=8)
        with VM(disk, args.output, name="files-restart", snapshot=True) as vm:
            vm.shell("open /Trash")
            field(vm, "ctrl-f", "report")
            vm.key("delete")  # Restore at original location.
            vm.key("esc")
            vm.key("esc")
            vm.shell("cat /file-check/drafts/report", "original text")
            vm.shell("cat /file-check/report", "original text")
            vm.shell("stat " + capture, "SIZE")
            assert "KERNEL FAULT" not in vm.log()
    print("PASS: create, edit, rename, name conflict, search, copy, trash, restart, restore, screenshot and BMP view")


if __name__ == "__main__":
    main()
