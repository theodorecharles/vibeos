#!/usr/bin/env python3
"""Boot the transport probe on disposable disks. Pass --gl to include VirGL."""
import argparse
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def build(d):
    def run(*args):
        subprocess.run(args, cwd=ROOT, check=True)

    run("make", "-s", f"BUILD_DIR={d}", d / "boot.bin", d / "start.o", d / "gpu/transport.o")
    run("gcc", "-m32", "-ffreestanding", "-fno-stack-protector", "-fno-pie", "-Os",
        "-Ikernel/gpu", "-c", "tests/gpu-transport.c", "-o", d / "probe.o")
    run("ld", "-m", "elf_i386", "--build-id=sha1", "-nostdlib", "-T", "kernel/linker.ld",
        "-o", d / "kernel.elf", d / "start.o", d / "probe.o", d / "gpu/transport.o")
    run("objcopy", "-O", "binary", d / "kernel.elf", d / "kernel.bin")
    sectors = ((d / "kernel.bin").stat().st_size + 511) // 512
    run("nasm", "-f", "bin", f"-DKERNEL_SECTORS={sectors}", "boot/stage2.asm", "-o", d / "stage2.bin")
    run(sys.executable, "scripts/build-image.py", d / "probe.img", "--build", d)


def read_cursor(stream):
    # RFB RichCursor (-239) supplies a shape and hotspot independently of
    # guest screen captures, which intentionally omit hardware overlays.
    while True:
        msg, _, count = struct.unpack(">BBH", stream.read(4))
        assert msg == 0, msg
        for _ in range(count):
            x, y, w, h, encoding = struct.unpack(">HHHHi", stream.read(12))
            assert encoding in (0, -239) and w <= 4096 and h <= 4096
            pixels = stream.read(w * h * 4)
            if encoding == -239:
                mask = stream.read(((w + 7) // 8) * h)
                if (w, h) == (64, 64):
                    assert (x, y) == (9, 9)
                    assert pixels[:3] == b"\x00\x00\xff" and pixels[-4:-1] == b"\x00\xff\x00"
                    assert pixels[36:39] == b"\xff\x00\x00"
                    assert mask[8:16] == b"\x00\x40" + bytes(6)
                    return


def probe(d, device, gl_node=None):
    path, log = d / "vnc.sock", d / "debug.log"
    display = f"egl-headless,rendernode={gl_node}" if gl_node else "none"
    expected = "PASS VirGL" if gl_node else "PASS 2D"
    if device == "VGA":
        expected = "no virtio-gpu PCI device"
    args = ["qemu-system-x86_64", "-machine", "pc,accel=kvm:tcg", "-nodefaults", "-m", "128",
            "-no-reboot", "-drive", f"file={d}/probe.img,format=raw,if=ide,snapshot=on",
            "-display", display, "-device", device, "-vnc", f"unix:{path}", "-S",
            "-monitor", "stdio", "-debugcon", f"file:{log}"]
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL) as vm:
        try:
            deadline = time.monotonic() + 45
            while not path.exists() and vm.poll() is None:
                if time.monotonic() > deadline:
                    raise TimeoutError("QEMU VNC startup")
                time.sleep(.02)
            with socket.socket(socket.AF_UNIX) as client:
                client.settimeout(40)
                client.connect(str(path))
                with client.makefile("rb") as stream:
                    version = stream.read(12)
                    assert version == b"RFB 003.008\n"
                    client.sendall(version)
                    security = stream.read(stream.read(1)[0])
                    assert 1 in security
                    client.sendall(b"\x01")
                    result = stream.read(4)
                    assert result == bytes(4)
                    client.sendall(b"\x01")
                    w, h, fmt, size = struct.unpack(">HH16sI", stream.read(24))
                    stream.read(size)
                    assert fmt[:4] == bytes([32, 24, 0, 1])
                    client.sendall(struct.pack(">BBHii", 2, 0, 2, -239, 0))
                    client.sendall(struct.pack(">BBHHHH", 3, 0, 0, 0, w, h))
                    vm.stdin.write(b"cont\n")
                    vm.stdin.flush()
                    while not log.read_bytes().endswith(b"\n") and vm.poll() is None:
                        if time.monotonic() > deadline:
                            raise TimeoutError(device)
                        time.sleep(.02)
                    assert log.read_text().strip() == expected, log.read_text()
                    if device != "VGA":
                        read_cursor(stream)
                    print(f"{device} passed ({expected})")
        finally:
            try:
                vm.communicate(b"quit\n", timeout=3)
            except subprocess.TimeoutExpired:
                vm.kill()
                vm.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gl", nargs="?", const="/dev/dri/renderD128", metavar="RENDERNODE")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vibe-transport-") as tmp:
        directory = Path(tmp)
        build(directory)
        probe(directory, "VGA")
        probe(directory, "virtio-vga")
        if args.gl:
            probe(directory, "virtio-vga-gl", args.gl)
            probe(directory, "virtio-gpu-gl-pci", args.gl)
