"""Coordinate image builders and refuse writes to a live or suspended guest disk."""
import contextlib
import fcntl
from pathlib import Path
import re
import shutil
import subprocess

@contextlib.contextmanager
def offline_disk(path):
    path = Path(path)
    with path.with_suffix('.build.lock').open('a+b') as build_lock:
        fcntl.flock(build_lock, fcntl.LOCK_EX)
        vmx = path.with_suffix('.vmx')
        if vmx.exists():
            config = vmx.read_text(errors='replace')
            if re.search(r'^checkpoint\.vmState\s*=\s*"[^"]+"', config, re.M | re.I):
                raise OSError('VM suspended. Resume it and shut down before updating this disk.')
            entry = re.search(r'^ide0:0\.fileName\s*=\s*"([^"]+)"', config, re.M | re.I)
            if entry and Path(entry[1]).name != path.with_suffix('.vmdk').name:
                raise OSError('VM uses a different disk or snapshot. Build to a separate BUILD_DIR.')
            if vmx.with_suffix('.vmx.lck').exists():
                raise OSError('VMware holds this VM. Shut it down before updating its disk.')
        if path.exists() and shutil.which('fuser'):
            if subprocess.run(['fuser', '-s', str(path)]).returncode == 0:
                raise OSError('Disk is open. Close the VM before updating this image.')
        yield
