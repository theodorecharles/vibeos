#!/usr/bin/env python3
"""Measure the visible desktop and guest actions on the same disposable QEMU configuration."""
import argparse
import json
import os
from pathlib import Path
import runpy
import statistics
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]

def host_cpu_seconds(vm):
    stat = Path(f"/proc/{vm.process.pid}/stat").read_text().rsplit(")", 1)[1].split()
    return (int(stat[11]) + int(stat[12])) / os.sysconf("SC_CLK_TCK")

def action(vm, command, marker):
    vm.text(command, enter=False)
    offset = len(vm.log())
    start = time.monotonic()
    vm.hmp("sendkey ret 10")
    deadline = start + 60
    while marker not in vm.log()[offset:]:
        if time.monotonic() > deadline:
            raise RuntimeError(f"Timed out waiting for {marker}")
        time.sleep(.001)
    return round((time.monotonic() - start) * 1000, 1)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--output", type=Path, default=Path("build/benchmark"))
    parser.add_argument("--runs", type=int, default=5)
    args = parser.parse_args()
    rows = []
    hardware = ["-accel", "tcg", "-nic", "user,model=e1000", "-audiodev", "none,id=quiet",
                "-device", "intel-hda", "-device", "hda-output,audiodev=quiet"]
    for index in range(args.runs):
        with VM(args.image, args.output, name=f"run-{index+1}", extra_args=hardware, measure_desktop=True) as vm:
            time.sleep(1)
            cpu, stamp = host_cpu_seconds(vm), time.monotonic()
            time.sleep(4)
            idle = round(100 * (host_cpu_seconds(vm)-cpu) / (time.monotonic()-stamp), 2)
            shell = action(vm, "perf", "Desktop frames:")
            launch = action(vm, "doom", "DOOM active")
            vm.key("f12", .3)
            vm.key("esc")
            restored = action(vm, "echo responsive", "\nresponsive\n")
            rows.append(dict(desktop_ms=round(vm.desktop_ms), idle_core_pct=idle,
                             shell_ms=shell, doom_launch_ms=launch, return_shell_ms=restored))
    medians = {key: statistics.median(row[key] for row in rows) for key in rows[0]}
    report = json.dumps(dict(runs=rows, median=medians), indent=2)
    (args.output / "timings.json").write_text(report + "\n")
    print(report)

if __name__ == "__main__":
    main()
