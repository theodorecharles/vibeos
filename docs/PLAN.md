# VibeOS architecture and roadmap

## Implemented milestone

VibeOS boots a C/NASM desktop kernel with persistent VibeFS2, a command shell,
PS/2 input, a software window compositor, a hardware timer, and a port of the
original DOOM engine. The preferred display is 1280×800×32; supported requested
resolutions extend to 1920×1080. DOOM is compiled from vendored source with a
local freestanding runtime.

The OS is monolithic and shares one address space. Shell utilities and GUI apps
are built-in functions. DOOM is a cooperative application: the kernel supplies
disk, time, keyboard events, and framebuffer presentation. These platform
services are not a general process or POSIX API.

## Boot and interrupts

1. The BIOS loads the custom 512-byte boot sector at physical `0x7C00`.
2. Stage one loads the second-stage loader into `0x8000`.
3. Stage two collects an E820 memory map, enumerates VBE modes, enables A20 and
   x87, and enters protected mode with a flat GDT.
4. ATA PIO loads the kernel from LBA 16 to physical `0x100000`.
5. The assembly entry clears BSS and calls `kmain`.
6. The kernel initializes serial logging, graphics, the filesystem, IDT/PIC, and
   a 1000 Hz PIT timer, then runs its desktop event loop.

The IDT provides exception handling and a timer IRQ entry. PS/2 data still uses
polling. Timer interrupts provide monotonic milliseconds and allow CPU halt
between work. The desktop redraw limiter reduces redundant work; DOOM follows
its classic 35 Hz simulation clock. Performance depends on emulator, mode,
storage access, and workload. `perf` reports measured counters.

The supported boot path is a BIOS VM with the boot disk as primary-master IDE.
UEFI, AHCI/NVMe, USB input, and arbitrary physical hardware need more drivers.

## Physical memory layout

| Physical region | Purpose |
| --- | --- |
| `0x5000` | Boot information: framebuffer and memory-map count |
| `0x5200`, `0x5400` | VBE scratch buffers |
| `0x6000` | Up to 64 E820 memory-map entries |
| `0x7C00` | BIOS boot sector |
| `0x8000` | Second-stage loader |
| `0x00100000` | Kernel and DOOM code/data/BSS |
| `0x00800000` | Backbuffer, up to 1920×1080×4 bytes |
| `0x01000000` | Previous frame for tile comparison |
| `0x01F00000` | Initial kernel stack top, growing downward |
| `0x02000000`–`0x05FFFFFF` | 64 MiB DOOM runtime heap |
| BIOS-provided framebuffer address | Video device memory |

The linker rejects kernel/BSS growth into the backbuffer at 8 MiB. Default VMs
provide 128 MiB RAM. The kernel checks E820 for the contiguous DOOM heap before
launching. These fixed regions are not a page allocator or virtual memory.

## Disk and persistence

The raw IDE image is 128 MiB; sectors are 512 bytes.

| LBA / offset | Contents |
| --- | --- |
| LBA 0 | First-stage boot sector |
| LBA 1–15 | Reserved second-stage loader area |
| LBA 16–2047 | Kernel binary; image builder enforces this bound |
| LBA 2048 | VibeFS2 superblock |
| LBA 2049–2056 | VibeFS2 node table |
| LBA 2057 onward | 64 fixed file slots, 8 sectors each |
| LBA 8191 | IWAD metadata (`VIBEWAD1`) |
| LBA 8192 / 4 MiB | IWAD data |
| LBA 196608 / 96 MiB | DOOM save/config superblock (`VIBESAV1`) |
| LBA 196609–196610 | DOOM save/config directory |
| LBA 196611 onward | 16 save/config slots of 256 KiB each |

VibeFS2 has a root node, file/directory types, parent links, 27-byte names, and
4096-byte file contents. Shell, Files, and Editor share this filesystem. Commands
include recursive listing/search/size reporting, text filters, append, scripts,
and redirection. Utilities do not spawn processes. Paths are case insensitive.

IWADs and DOOM saves use separate storage so they can exceed VibeFS's small file
limit. The runtime opens the installed IWAD read-only and persists saves/config
in its dedicated slots.

`scripts/build-image.py` rebuilds boot/kernel sectors in a temporary copy and
atomically replaces the image, preserving the other regions.
`scripts/doom-assets.py` verifies the pinned Freedoom archive and validates IWAD
lump bounds. Metadata is written after game data, so an interrupted install
appears absent. Stop the VM before rebuilding/installing. `make clean` deletes
the image and its persistent data.

## Graphics and windows

The loader searches VBE modes for the requested size and XRGB8888 linear
framebuffer layout. Fallbacks are 1280×720, 1024×768, 800×600, 640×480, and VGA
320×200. `VIDEO_WIDTH`/`VIDEO_HEIGHT` are build parameters; runtime mode switching
is not implemented.

Primitives respect clipping, framebuffer bounds, and pitch. The compositor draws
in RAM, tracks damage, compares 32×32 tiles against the previous frame, and
copies changed areas. Native 32-bit mode uses bulk pixel copies. Cursor updates
restore only old/new cursor rectangles. A frame limiter reduces redundant work;
there is no GPU acceleration or hardware-vsync guarantee. The built-in font has
an 8×12 cell for higher-resolution readability.
Fullscreen DOOM copies its contiguous game viewport directly, avoiding a
desktop tile comparison for frames that normally change across most of the view.

The six desktop apps each retain one window. The window manager provides:

- Dense z ranks and focus transfer when an active window closes/minimizes.
- Content clipping, fitted labels, adaptive initial placement, and a taskbar
  that fits the screen width.
- Titlebar dragging, double-click maximize/restore, edge/corner resizing, and
  restoring maximized/snapped windows by dragging.
- Left/right snap, top-edge maximize, tiled/cascaded layouts, and show-desktop
  restoration of the previously visible set.
- Distinct close/minimize actions. Closed windows leave the taskbar; reopening
  keeps in-memory content, including unsaved editor text.
- Accent, wallpaper, shadow, and edge-snap settings for the current boot.
- File selection scrolling, editor caret scrolling, terminal output wrapping,
  and command-line horizontal scrolling.

`F7`/`F8`, `F9`, `F10`, and `F11` expose snap, tile, cascade, and show desktop.
The shell offers `snap left|right|restore`, `tile`, and `cascade`. `F12` returns
from fullscreen DOOM to the desktop; relaunch resumes it. Game-menu Quit ends
the engine until reboot.

## DOOM source and adapter

`third_party/doomgeneric` is pinned to commit
`dcb7a8dbc7a16ce3dda29382ac9aae9d77d21284`, an id Software engine descendant
through Chocolate Doom/fbDOOM/doomgeneric under GPL-2.0-or-later. Attribution and
local patches are in
[`third_party/doomgeneric/VIBEOS.md`](../third_party/doomgeneric/VIBEOS.md).

`kernel/doom/doom.mk` compiles the renderer, game logic, menus, WAD loader, and
other engine sources into the kernel. `kernel/doom` provides minimal C headers,
runtime, allocator, file I/O, time, keyboard translation, and lifecycle adapter.
The game uses no host SDL, X11, libc, or emulator inside the OS.

The classic 320×200 renderer is scaled by an integer factor to fit the display.
Menus, movement, weapons, automap, and disk-backed save/load work through the
ported engine. F12 suspends without discarding state. Audio, multiplayer, and
Dehacked remain disabled.

Default game data is official Freedoom 0.13.0 with pinned SHA-256 verification.
Users can install their own `doom1.wad`, `doom.wad`, or `doom2.wad`. Commercial
game assets are not part of the source distribution.

## Validation

- `make test`: unit checks and QEMU integration with captured desktop evidence and
  disposable or snapshot disk state.
- `make test-unit`: all host-only shell, disk-image, window, and runtime checks.
- `make test-doom`: game asset setup, unit checks, and QEMU gameplay/suspend/resume.
- `make test-doom-save`: temporary-disk save, cold boot, load, and ammunition
  preservation regression with screenshots under `build/doom-save-test/`.
- `python3 tests/test_shell.py`: actual shell/VibeFS logic with memory-backed
  ATA, checking commands, quoting, redirection, scripts, history, completion,
  bounds, and malformed-input fuzzing under ASan/UBSan.
- `make test-doom-runtime`: the game's freestanding 32-bit runtime executed on
  Linux without a host C library.
- `tests/wm-check.c`: layout bounds/non-overlap from 320×200 through 1920×1080,
  snap/maximize restoration, focus/close/reopen, dense ranks after 10,000 focus
  operations, desktop restoration, resizing, drag-to-snap, and menu bounds.
- `make screenshots`: keyboard-driven tour of the desktop apps.

Standalone window-test build commands are in the README. QEMU evidence verifies
the supported virtual hardware path, not broad real-hardware compatibility.

## Next milestones

1. Add a physical page allocator, paging, E820 reservations, protected stacks,
   and more precise fault diagnostics.
2. Move PS/2 delivery to IRQ queues; add mouse-wheel input, clipboard, selection,
   and richer editor navigation.
3. Introduce tasks, scheduling, ring-3 isolation, syscalls, and an ELF loader.
   Move shell utilities and GUI apps out of the kernel.
4. Expand VibeFS with allocated blocks, larger files, more nodes, timestamps,
   permissions, recovery guarantees, and an explicit disk-migration path.
5. Add a reusable application/window API, multiple instances, richer text,
   persistent desktop settings, and runtime display configuration.
6. Add sound hardware and DOOM audio, then networking and additional supported
   virtual-machine storage/input drivers.
