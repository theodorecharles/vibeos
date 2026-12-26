#!/usr/bin/env python3
"""Exercise two VibeOS ring-3 address spaces and single-slot fallback in QEMU."""

import argparse
import os
from pathlib import Path
import runpy
import threading

libweb = runpy.run_path(str(Path(__file__).with_name("test-libweb.py")))
VM = libweb["VM"]
HEARTBEAT = "probe: private memory and SSE2 intact\n"
STARTED = "ELF64: started /bin/lady\n"
CANCELLED = "ELF64: cancelled\n"
EXITED = "ELF64: exit 0\n"
RENDERED = ", 1 links\n"


def send_batch(vm, *chords):
    # Give the guest one keyboard batch. A small page can otherwise finish
    # parsing in the gap between two separate QMP requests on fast hosts.
    events = []
    for chord in chords:
        codes = chord.split("-")
        for down in (True, False):
            for code in codes if down else reversed(codes):
                events.append({"type": "key", "data": {
                    "down": down, "key": {"type": "qcode", "data": code}}})
    vm.command("input-send-event", {"events": events})


def expect(vm, start, *markers):
    for marker in markers:
        vm.wait_text(marker, seconds=8, start=start)
        start = vm.log().index(marker, start) + len(marker)


def check_log(vm):
    log = vm.log()
    for bad in ("probe: failed", "KERNEL FAULT", "ELF64: fault", "ELF64: timed out"):
        if bad in log:
            raise AssertionError(log)


def exercise(vm, server):
    vm.wait_text("ELF64: 2 slots")
    # Complete the network fetch before starting the timed memory probe.
    # The engine toggles below use the same bytes on every pass.
    vm.shell(f"browser http://10.0.2.2:{server.server_port}/article")
    vm.wait_text(RENDERED, seconds=35)
    vm.key("ctrl-p")  # Keep this response in the classic reader.
    vm.key("esc")
    vm.shell("run probe -w", HEARTBEAT)
    vm.shell("browser")
    start = len(vm.log())
    vm.key("ctrl-p")
    expect(vm, start, STARTED, EXITED, RENDERED, HEARTBEAT)
    vm.screenshot("concurrent")

    # Cancel the worker by switching engines before its next dispatch.
    # The heartbeat must continue from the original Terminal process.
    vm.key("ctrl-p")
    start = len(vm.log())
    send_batch(vm, "ctrl-p", "ctrl-p")
    expect(vm, start, STARTED, CANCELLED, HEARTBEAT)
    if "LibWeb HTML:" in vm.log()[start:]:
        raise AssertionError("cancelled worker published a document")

    # Reverse the roles. Start a fresh parse, switch to Terminal and cancel
    # its sleeping probe. The already-started worker must finish normally.
    start = len(vm.log())
    send_batch(vm, "ctrl-p", "esc", "s", "t", "o", "p", "ret")
    expect(vm, start, STARTED, "stop\n", CANCELLED, EXITED, RENDERED)
    start = len(vm.log())
    vm.shell("run probe")
    expect(vm, start, "probe: stack, memory and syscalls passed", EXITED)
    vm.screenshot("independent-stop")
    if server.requests != ["/article"]:
        raise AssertionError(server.requests)
    check_log(vm)


def fallback(vm):
    vm.wait_text("ELF64: ready")
    if "ELF64: 2 slots" in vm.log():
        raise AssertionError("unexpected second address space at 256 MiB")
    vm.shell("run probe -w", HEARTBEAT)
    start = len(vm.log())
    vm.shell("run lady")
    expect(vm, start, "A program is running", HEARTBEAT)
    vm.shell("stop", CANCELLED)
    start = len(vm.log())
    vm.shell("run lady")
    expect(vm, start, STARTED, EXITED)
    check_log(vm)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/libweb-dual"))
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()

    def boot(memory):
        return VM(args.image, args.output, name=f"dual-{args.accel}-{memory}", memory=memory,
                  qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
                  extra_args=["-accel", args.accel, "-nic", "user,model=e1000"])

    with libweb["ThreadingHTTPServer"](("127.0.0.1", 0), libweb["Site"]) as server:
        server.requests = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with boot(512) as vm:
                exercise(vm, server)
        finally:
            server.shutdown()
            thread.join()
    with boot(256) as vm:
        fallback(vm)
    print(f"PASS ({args.accel}): concurrent LibWeb and Terminal, memory and SSE2 "
          "preservation, independent cancellation and 256 MiB fallback")


if __name__ == "__main__":
    main()
