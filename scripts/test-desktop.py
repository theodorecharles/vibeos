#!/usr/bin/env python3
"""Exercise desktop focus and document recovery on a disposable QEMU session."""
import argparse
from pathlib import Path
import runpy
import re
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def pointer(vm, x, y, width, height, down=None):
    events = [
        {"type": "abs", "data": {"axis": axis, "value": pixel * 32767 // (size - 1)}}
        for axis, pixel, size in [("x", x, width), ("y", y, height)]
    ]
    if down is not None:
        events.append({"type": "btn", "data": {"button": "left", "down": down}})
    vm.command("input-send-event", {"events": events})
    time.sleep(.12)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/desktop-test")
    args = parser.parse_args()
    with VM(args.image, args.output, name="work") as vm:
        vm.shell("mkdir /desktop-check")
        vm.shell("edit /desktop-check/note")
        vm.text("echo clipboard-ok", enter=False)
        vm.key("ctrl-a")
        vm.key("ctrl-c")
        vm.key("ctrl-x")
        vm.key("ctrl-z")
        vm.key("ctrl-y")
        vm.key("ctrl-v")
        vm.key("ctrl-s")
        vm.wait_text("EDITOR SAVED")
        vm.key("f8")
        vm.key("alt-tab")
        vm.key("f7")
        start = len(vm.log())
        vm.key("ctrl-v")
        vm.key("ret")
        vm.wait_text("\nclipboard-ok\n", start=start)
        vm.screenshot("editor-terminal")

        # Move Editor to the second desktop and continue editing there.
        vm.key("alt-tab")
        vm.key("ctrl-alt-shift-right")
        vm.key("end")
        vm.text(" unsaved", enter=False)
        vm.key("alt-f4")
        vm.screenshot("editor-close-prompt")
        vm.key("esc")
        vm.key("ctrl-alt-left")
        vm.shell("echo working-on-desk-one", "\nworking-on-desk-one\n")
        # Opening the dirty document's window follows it to its desk.
        vm.key("f1")
        vm.text("edi")
        start = len(vm.log())
        vm.key("ctrl-s")
        vm.wait_text("EDITOR SAVED", start=start)
        vm.key("esc")
        vm.shell("cat /desktop-check/note", "echo clipboard-ok unsaved")

        # Preserve both versions if a different application changed the file.
        vm.shell("edit /desktop-check/note")
        vm.text(" draft", enter=False)
        vm.key("esc")
        vm.shell("write /desktop-check/note external")
        vm.key("f1")
        vm.text("editor")
        start = len(vm.log())
        vm.key("ctrl-s")
        vm.wait_text("EDITOR SAVE FAILED", start=start)
        vm.screenshot("editor-save-conflict")
        vm.key("esc")
        vm.shell("saveas /desktop-check/recovered", "DOCUMENT SAVED")
        vm.shell("cat /desktop-check/recovered", "echo clipboard-ok unsaved draft")
        vm.shell("cat /desktop-check/note", "\nexternal")

        vm.shell("edit /desktop-check/recovered")
        vm.text(" discarded", enter=False)
        vm.key("alt-f4")
        vm.key("tab")
        vm.key("ret")
        vm.key("esc")
        vm.shell("cat /desktop-check/recovered", "echo clipboard-ok unsaved draft")
        assert "draft discarded" not in vm.log()
        vm.shell("edit /desktop-check/recovered")
        vm.key("ctrl-f")
        vm.text("UNSAVED")
        vm.key("esc")
        vm.text("kept", enter=False)
        vm.key("ctrl-s")
        vm.key("esc")
        vm.shell("cat /desktop-check/recovered", "echo clipboard-ok kept draft")

        # A click outside the launcher must only dismiss it. Aim at the
        # terminal close button, then execute a command without refocusing.
        vm.key("f8")
        vm.screenshot("before-menu-dismiss")
        width, height = map(int, re.search(r"Graphics (\d+)x(\d+)", vm.log()).groups())
        vm.key("f1")
        if "absolute" in vm.log().lower():
            click_x = width - 8 - 18
            pointer(vm, click_x, 50, width, height, True)
            pointer(vm, click_x, 50, width, height, False)
            vm.shell("echo click-dismiss-ok", "\nclick-dismiss-ok\n")
        else:
            vm.key("esc")
        assert "KERNEL FAULT" not in vm.log()
    print("PASS: desktop focus, two workspaces, clipboard, undo/redo, save, close and conflict recovery")


if __name__ == "__main__":
    main()
