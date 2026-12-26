#!/usr/bin/env python3
"""Open a VibeOS VM in Workstation, optionally bridging COM2 to host Codex."""

import argparse
from contextlib import contextmanager
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import time

from disk_access import offline_disk

VMRUN = ["vmrun", "-T", "ws"]
SERIAL = re.compile(r"^\s*serial1\.", re.I)


def running(vmx):
    output = subprocess.check_output([*VMRUN, "list"], text=True, timeout=20)
    return any(Path(name).resolve() == vmx for name in output.splitlines() if name.startswith("/"))


def settings(endpoint):
    return [
        'serial1.present = "TRUE"',
        'serial1.startConnected = "TRUE"',
        'serial1.fileType = "pipe"',
        f'serial1.fileName = "{endpoint}"',
        'serial1.pipe.endPoint = "client"',
        'serial1.tryNoRxLoss = "TRUE"',
        'serial1.yieldOnMsrRead = "TRUE"',
    ]


def replace_config(vmx, lines):
    with tempfile.NamedTemporaryFile(dir=vmx.parent, delete=False, mode="w") as tmp:
        path = Path(tmp.name)
        try:
            tmp.write("\n".join(lines) + "\n")
            tmp.flush()
            path.chmod(vmx.stat().st_mode & 0o777)
            path.replace(vmx)
        finally:
            path.unlink(missing_ok=True)


def restore(vmx, endpoint=None):
    # A launcher interrupted while the VM was running must defer removal until
    # the next powered-off launch. Retain all Workstation-generated changes.
    marker = vmx.with_suffix(".codex-pipe")
    if not marker.exists():
        return
    saved = marker.read_text().strip()
    if endpoint is not None and saved != str(endpoint):
        return
    if marker.is_symlink() or not re.fullmatch(r"/tmp/vibeos-codex-[a-z0-9_]+/bridge\.sock", saved):
        raise OSError(f"Unrecognized bridge marker {marker}")
    lines = vmx.read_text().splitlines()
    serial = [line for line in lines if SERIAL.match(line)]
    if serial:
        if sorted(serial) != sorted(settings(saved)):
            raise OSError(f"COM2 settings changed. Review {vmx} and {marker} before starting.")
        replace_config(vmx, [line for line in lines if not SERIAL.match(line)])
    marker.unlink()


@contextmanager
def bridge(endpoint, codex=None):
    script = Path(__file__).with_name("codex-bridge.py")
    command = [sys.executable, script, "--socket", endpoint]
    if codex is not None:
        command.extend(["--codex", codex])
    process = subprocess.Popen(command)
    try:
        deadline = time.monotonic() + 10
        while not endpoint.is_socket():
            if process.poll() is not None or time.monotonic() >= deadline:
                raise OSError("Codex bridge failed to start")
            time.sleep(.05)
        yield process
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def launch(vmx, endpoint=None):
    with offline_disk(vmx.with_suffix(".img")):
        if running(vmx):
            raise OSError("VibeOS is already running in Workstation")
        restore(vmx)
        if endpoint:
            lines = vmx.read_text().splitlines()
            if any(SERIAL.match(line) for line in lines):
                raise OSError("VM already has a COM2 device. Its settings were left unchanged.")
            with vmx.with_suffix(".codex-pipe").open("x") as marker:
                marker.write(str(endpoint) + "\n")
            replace_config(vmx, lines + settings(endpoint))
        subprocess.run([*VMRUN, "start", vmx, "gui"], check=True)


def launch_with_codex(vmx):
    with tempfile.TemporaryDirectory(prefix="vibeos-codex-", dir="/tmp") as directory:
        endpoint = Path(directory) / "bridge.sock"
        try:
            with bridge(endpoint) as process:
                launch(vmx, endpoint)
                print("Keep this terminal open. Ctrl+C disconnects the Codex bridge and leaves the VM running.",
                      flush=True)
                while running(vmx):
                    if process.poll() is not None:
                        raise OSError("Codex bridge stopped unexpectedly")
                    time.sleep(2)
        finally:
            marker = vmx.with_suffix(".codex-pipe")
            if marker.exists() and marker.read_text().strip() == str(endpoint):
                try:
                    with offline_disk(vmx.with_suffix(".img")):
                        if running(vmx):
                            raise OSError("VM is running")
                        restore(vmx, endpoint)
                except (OSError, subprocess.SubprocessError) as error:
                    print(f"{error}. COM2 cleanup deferred until the next powered-off launch.", file=sys.stderr)


def interrupted(*args):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vmx", type=Path)
    parser.add_argument("--codex", action="store_true", help="Allow the guest to send requests to host Codex")
    args = parser.parse_args()
    vmx = args.vmx.resolve()
    if vmx.suffix != ".vmx" or not all(vmx.with_suffix(ext).is_file() for ext in (".vmx", ".img", ".vmdk")):
        parser.error("Expected a VibeOS .vmx and sibling .img and .vmdk files")
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGHUP, interrupted)
    try:
        if args.codex:
            launch_with_codex(vmx)
        else:
            launch(vmx)
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, subprocess.SubprocessError) as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
