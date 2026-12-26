# Native programs and jobs

## Run a program

Open Terminal and enter `programs`. This lists entries on AppFS, the read-only application volume. Names such as `/bin/file` identify packaged executables. A listed data file can be read by a program but cannot itself run.

Enter each command below after the previous one finishes. The command `run file` inspects file headers. The native `run wc` reads one or more files in chunks. The built-in `wc` in Terminal counts one VibeFS file directly.

```
programs
run file /bin/wc /home/user/notes.txt
run wc /home/user/notes.txt /README.TXT
run probe
```

Packaged names expand under `/bin`, so `run file` and `run /bin/file` choose the same utility. Use the full path for a program you compiled, such as `run /home/user/demo`. See [the Vibe language](19-vibe.md), [the C compiler](14-tools.md) and [how to open a graphical canvas](14-tools.md#draw-in-a-window).

If `/bin/lady` is listed, `run lady` exercises the HTML parser on a sample. Use [Browser](09-browser.md) to view a page.

## Understand the result

Programs run while the desktop stays responsive. A line ending in `exit 0` usually means success. A different number comes from the program. Check earlier output for details. A fault or timeout ends that task. Return to Terminal and press Page Up to inspect the messages. `stop` cancels an active task in Terminal's slot. It cannot reverse changes already written.

Only one Terminal program runs at once. With the supplied 512 MiB configuration, Browser can also run its HTML worker in a separate address space. A 256 MiB VM may have only one shared slot. If a program is busy, wait before starting the next task or opening a complex page.

The loader expects a static ELF64 executable built for VibeOS. Windows, Linux and macOS applications use other system interfaces. Renaming them cannot make them run here. On a guest missing 64-bit mode, NX or sufficient RAM, desktop tools can still work while `run` is unavailable.

## Protected jobs

1. In Files, select a document and press Ctrl+I. The Terminal equivalent is `analyze /home/user/notes.txt`.
2. Open System from F1 and select Jobs. The worker counts bytes, words and newlines in a private copy.
3. You can keep editing the original while the job runs. Repeat the analysis after saving if you want an updated count.
4. To interrupt a busy analysis, choose Cancel job. Terminal's native `stop` command controls a different task.

The document worker runs with its own code, data and stack. A timer gives the desktop turns while it works. If the worker faults, details can be saved in `/etc/last-job-fault.txt`. The `jobcheck` commands in [the reference](07-commands.md#programs-and-development) deliberately trigger failure paths.

## Diagnostic programs

- `run probe` checks startup, allocation, timing and processor state. `run probe -o` tests several lines of output.
- `run probe -w` checks work across repeated sleeps for about eight seconds. Type `stop` to end it early.
- `run probe /home/user/probe.bin` creates a new 8,193-byte test file and checks readback. Use an unused name.
- `run fault`, `run fault write` and `run fault x` deliberately violate memory protections. A page fault reported as fault 14 is the expected outcome.
- `run spin` deliberately loops until cancelled or stopped by its budget. Avoid starting it during important work.

These diagnostics are optional. You do not need them to run a normal program. See [how tasks run](16-system.md) for the boundaries of process isolation.
