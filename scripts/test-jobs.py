#!/usr/bin/env python3
"""Exercise ring-3 task completion, protection faults, preemption and cancel."""
import argparse
from pathlib import Path
import runpy

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/jobs-test")
    args = parser.parse_args()
    with VM(args.image, args.output, name="jobs") as vm:
        vm.shell(r'write /job-note "one two\nthree"', "OK")
        expected = "13 bytes, 3 words, 1 newline"
        vm.shell("analyze /job-note", expected)
        vm.shell("jobcheck fault", "Job stopped: invalid instruction (vector 6")
        vm.shell("jobcheck bounds", "Job stopped: access denied")
        vm.shell("cat /etc/last-job-fault.txt", "Task: Diagnostic: bounds")
        vm.shell("analyze /job-note", expected)
        vm.shell("jobcheck loop", "Job started")
        vm.shell("analyze /job-note", "A job is running")
        vm.shell("edit /job-edit")
        vm.text("still responsive", enter=False)
        start = len(vm.log())
        vm.key("ctrl-s")
        vm.wait_text("EDITOR SAVED", start=start)
        vm.key("esc")
        vm.shell("system")
        vm.key("left")  # Overview -> Jobs.
        vm.screenshot("busy-worker")
        start = len(vm.log())
        vm.key("delete")
        vm.wait_text("Job cancelled", start=start)
        vm.key("esc")
        vm.shell("cat /job-edit", "still responsive")
        vm.shell("analyze /job-note", expected)
        assert "KERNEL FAULT" not in vm.log()
    print("PASS: protected word count, instruction and memory faults, preemption, editor save, System cancel and restart")


if __name__ == "__main__":
    main()
