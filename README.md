# VibeOS

A bootable, freestanding 32-bit x86 hobby OS with a graphical desktop, a
persistent filesystem, a command shell, and the original DOOM engine compiled
from C source. Runs in QEMU or a BIOS/IDE VMware virtual machine.

The kernel and desktop use C and NASM. DOOM uses the GPL-licensed doomgeneric
port of id Software's released engine and runs directly inside VibeOS with a
local runtime and hardware adapter. See
[source provenance and licensing](third_party/doomgeneric/VIBEOS.md).

## Build and play

Required tools: GCC with the x86 `-m32` compiler target, binutils, NASM, Make,
Python 3, and QEMU (`qemu-system-i386`) for local execution. A 32-bit host C
library is not needed for the freestanding kernel build.

```sh
make doom-image
make run
```

`make doom-image` compiles the engine and OS, downloads the official Freedoom
0.13.0 game data with a pinned SHA-256 check, and installs the IWAD into the disk
image. Launch **DOOM** from the desktop icon, applications menu, or `doom` shell
command. Freedoom supplies freely distributable game content for the DOOM
engine. To play the original game, supply your own IWAD instead:

```sh
make doom-image WAD=/absolute/path/doom.wad
# Also supported: doom1.wad, doom2.wad, freedoom2.wad.
make run
```

`make` builds the desktop and engine without downloading game data. A previously
installed IWAD remains installed. `make doom-assets` fetches and verifies
Freedoom separately. Game data lives outside the small desktop filesystem.

The default VM has **128 MiB RAM** and requests **1280×800 at 32 bits per pixel**.
Request another supported VBE size at build time:

```sh
make image VIDEO_WIDTH=1920 VIDEO_HEIGHT=1080
make run VIDEO_WIDTH=1920 VIDEO_HEIGHT=1080
```

Keep the same resolution arguments when rebuilding or running. If the requested
mode is unavailable, the loader tries 1280×720, 1024×768, 800×600, and 640×480,
then VGA 320×200. VGA is a compatibility mode with limited desktop space.

| Artifact | Use |
| --- | --- |
| `build/vibeos.img` | Bootable 128 MiB raw IDE disk |
| `build/vibeos.vmdk` | VMware descriptor referring to the raw disk |
| `build/vibeos.vmx` | Open in VMware Workstation |
| `build/kernel.elf` | Linked kernel and DOOM engine with symbols |

Ordinary rebuilds preserve desktop files, the installed IWAD, and DOOM saves.
`make clean` deletes `build/`, including the disk and saved data. Stop the VM
before rebuilding or installing an IWAD into its disk.

## Desktop

Apps include Terminal, Files, Editor, Settings, System, About, and fullscreen
DOOM. Windows support focus cycling, minimize/restore, close/reopen, dragging,
double-click maximize, resizing on every edge and corner, snapping, tiling,
cascading, and a show-desktop toggle. Closing an app removes its taskbar entry;
reopening preserves in-memory content, including unsaved editor text.

Drag a titlebar to the left/right edge to snap on release, or to the top to
maximize. Dragging a maximized/snapped titlebar restores it. The taskbar adapts
to the screen width; its narrow rightmost button shows/restores the desktop.
Settings controls the accent, wallpaper, shadows, edge snapping, and layouts.

| Key | Action |
| --- | --- |
| `F1` | Applications menu |
| `F2` / `F3` | Next / previous visible window |
| `F4` | Save editor file |
| `F5` | Maximize / restore active window |
| `F6` | Minimize active window |
| `F7` / `F8` | Snap left / right |
| `F9` / `F10` | Tile / cascade visible windows |
| `F11` | Show desktop / restore windows |
| `Alt+F4` | Close active window |
| `Esc` | Close menu or focus Terminal |

In Files, Up/Down selects, Enter/Right opens, and Backspace/Left goes to the
parent directory. Lists follow the selection when it moves offscreen. The
editor wraps text and follows the caret through long files. Terminal output
wraps to the window width, and the command line scrolls horizontally.
Editor Up/Down moves between lines while retaining the preferred column, and
Tab inserts four spaces.

## Shell

Type `help` for the command overview. Commands and filesystem paths are case
insensitive. Utilities execute inside the kernel.

| Area | Commands |
| --- | --- |
| Navigation | `pwd`, `cd`, `ls`, `tree`, `find`, `stat` |
| Files | `cat`, `touch`, `write`, `append`, `cp`, `mv`, `rm`, `mkdir`, `rmdir` |
| Text | `echo`, `grep [-i] PATTERN FILE`, `wc FILE`, `head FILE [LINES]`, `tail FILE [LINES]`, `hexdump FILE` |
| Storage | `nodes`, `df`, `du [PATH]`, `sync`, `format confirm` |
| System | `uname`, `uptime`, `free`, `video`, `perf`, `reboot` |
| Apps | `edit PATH`, `open PATH`, `files`, `apps`, `settings`, `system`, `about`, `doom`, `gui` |
| Windows | `snap left`, `snap right`, `snap restore`, `tile`, `cascade` |
| Shell | `help`, `clear`, `history`, `source FILE` (or `. FILE`) |

The shell supports single/double quotes, escaped spaces, `;` command sequences,
`>` overwrite redirection, `>>` append redirection, and scripts with `#`
comments. Double-quoted strings accept `\n`, `\r`, and `\t` escapes.

```text
mkdir /projects
write /projects/notes.txt "First line\nSecond line\n"
grep -i second /projects/notes.txt
cat /projects/notes.txt > /projects/copy.txt
echo "Third line" >> /projects/copy.txt
wc /projects/copy.txt; stat /projects/copy.txt
write /projects/demo.sh "pwd\nls /projects\necho Done\n"
source /projects/demo.sh
snap left
```

Up/Down recall the last 16 commands; Left/Right move the insertion caret; Tab
completes commands and unquoted paths; Ctrl+A/E go to the start/end; Ctrl+U
clears input; Ctrl+C cancels it; Ctrl+L clears output.

## DOOM controls

The classic 320×200 renderer scales to fit the framebuffer; the desktop's
resolution does not change the engine's internal resolution. DOOM keeps its
original 35 Hz simulation timing.

| Key | Action |
| --- | --- |
| Arrows | Move and turn |
| `W`, `A`, `S`, `D` | Move and strafe |
| Ctrl | Fire |
| Space / `E` | Use a door or switch |
| Shift | Run |
| `1`–`7` | Select weapon |
| Tab | Automap |
| Esc | Game menu |
| `F2` / `F3` | Save / load game |
| `F12` | Return to desktop; launching DOOM again resumes |

Savegames and configuration persist separately from VibeFS. Selecting Quit in
the game menu ends the engine until the next OS reboot; use `F12` to switch
back to the desktop and resume later.

## Verification

```sh
make test
make test-doom
make test-doom-save
make screenshots
```

QEMU integration checks boot, shell, desktop, and game behavior and writes
results under `build/test-results/`. Test/screenshot runs use disposable or
snapshot disk state. The shell suite exercises the actual parser/filesystem
with memory-backed sectors, sanitizer checks, and malformed-input fuzzing.
The DOOM runtime test executes the exact freestanding 32-bit runtime on Linux.
`make test-unit` runs shell, disk-image, window-manager, and DOOM-runtime checks
without QEMU. `make test-doom` also installs game data and tests gameplay.
After installing an IWAD, `make test-doom-save` saves a game to a temporary disk,
cold boots, reloads it, and verifies the preserved ammunition value.

Window geometry, focus, snapping, restoration, and layout checks also run
without a VM or a 32-bit host C library:

```sh
gcc -m32 -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib \
  -fno-stack-protector -ffunction-sections -fdata-sections \
  -Wl,--gc-sections tests/wm-check.c -o /tmp/vibeos-wm-check
/tmp/vibeos-wm-check
```

`make run-qemu` boots without a graphical display and sends kernel/shell output
to the host terminal. Use `make run` for interactive keyboard/mouse input.

## Current limits

This is a single-address-space hobby kernel: no user processes, memory
protection, executable loader, general POSIX environment, or networking. Input
is PS/2 and storage is primary-master ATA IDE. DOOM audio, multiplayer, and
Dehacked support are not implemented. Graphics use software composition,
32-bit bulk copies, damage tracking, and a frame limiter; there is no GPU
acceleration or hardware vertical synchronization.

VibeFS has 64 nodes, names up to 27 bytes, and files up to 4096 bytes. Shell
limits are 127 input characters, 32 arguments, script nesting to depth 4, and
4096-byte redirected results. There are no pipelines, background jobs, or
external executables. Desktop settings last for the current boot.

See [architecture and next milestones](docs/PLAN.md) for the boot path, memory
and disk layouts, and remaining OS work.
