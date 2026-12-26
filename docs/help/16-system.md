# Inside VibeOS

## Inspect this VM

Open System with F1 or run `system` in Terminal. Click the page names or switch with Left and Right. Up and Down move the selection. A narrow window may shorten Overview to Info or Windows to Apps.

- Overview shows your build, usable memory, available file slots, display, audio output and network state. The `uname` command prints the version and 12-character build identifier.
- Windows lists open apps on either desk. Enter or Switch brings the selection forward. Delete or Close window requests a close.
- Events keeps up to 12 recent messages from this session. Times count from boot. Repeated identical messages may be combined.
- Jobs shows document analysis. Choose Cancel job if an analysis is still running. See [protected jobs](08-programs.md#protected-jobs).

Use Ctrl+C to copy a system report. Paste it into Editor and review the contents before sharing. Include the operation that failed, any message and the build identifier when describing a problem.

## From power to desktop

The VM firmware starts a BIOS boot loader on its IDE disk. The loader reads the VibeOS kernel and prepares a display. The kernel sets up memory, input, storage and devices. The sign-in process selects the working volume. The desktop then handles input, window drawing, network traffic and audio.

VibeOS has its own x86 kernel, drivers, filesystem, window manager and command shell. QEMU or Workstation supplies virtual hardware. The guest handles that hardware through its own drivers. Opening a website uses the guest network stack. The optional Codex connection uses a separate serial bridge.

## How storage works

The writable VibeFS volume holds documents and preferences. Each of its 64 entries identifies a file or folder. Files use fixed-size slots. When replacing data, the filesystem can write the new contents to another slot bank and then update the directory entry. This helps preserve the previous contents if writing the replacement fails. Keep backups for disk loss or corruption.

AppFS is a separate read-only application volume for native programs and resources such as Help. `programs` lists its entries. Game data and saves also live outside the desktop filesystem. A copy of an individual document cannot replace a [full VM backup](02-start.md#back-up-the-vm).

## How tasks run

The desktop, built-in shell commands, drivers and game are trusted kernel code. A protected document worker and native applications use restricted processor privileges. A timer lets the desktop regain control. The 32-bit kernel can run 64-bit applications in their own memory regions.

Native programs use VibeOS system calls for output, file access, allocation and timing. A task that violates memory permissions or exceeds a budget can be stopped. Isolation has limits. A program can still read accessible files through its allowed services. Review unfamiliar source before running it. See [native programs](08-programs.md).

## How a frame reaches the screen

The CPU draws app contents. In accelerated mode the desktop sends changed regions to window textures and uses VirGL to combine them with effects. The virtual display then hands a frame to the host. Software paths use a framebuffer and can update changed regions without this 3D pipeline. See [display and graphics](11-display.md).
