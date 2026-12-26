# Updates, packages and bootloader

VibeOS includes a persistent package manager (`vpkg`) with a graphical Software Center (`vibeupdate`), a self-updating kernel with bootable disk snapshots (`snapshot` and `sysupdate`), and the VibeBoot 2.0 graphical bootloader with interactive snapshot rollback and recovery modes.

## VibeOS Package Manager (vpkg)

The built-in `vpkg` package manager adds, upgrades and removes native programs and assets without rebuilding the base disk image.

- **10 MiB persistent Package Store**: Packages are stored in a dedicated 10 MiB writable disk region at `LBA 168000..188415`. Installed files persist across restarts alongside [VibeFS and AppFS](16-system.md#how-storage-works).
- **AppFS overlay**: Installed packages overlay the read-only AppFS volume transparently, so newly installed executables work immediately with `programs` and `run` (see [native programs](08-programs.md)).
- **CRC-32 verified package format** (`.vpkg`): Every `.vpkg` package carries a **CRC-32** integrity checksum that `vpkg` verifies before committing files to the Package Store and re-checks on demand.

### Terminal vpkg commands

Manage packages from Terminal using the `vpkg` command family:

```
vpkg list
vpkg repo
vpkg search audio
vpkg info synth
vpkg install synth
vpkg install /home/user/demo.vpkg
vpkg upgrade
vpkg upgrade synth
vpkg remove synth
vpkg verify
```

- `vpkg list`: Lists all packages currently installed in the writable Package Store along with version and size.
- `vpkg repo`: Displays packages available in the package repository catalog.
- `vpkg search <q>`: Searches package names and descriptions matching `<q>`.
- `vpkg info <pkg>`: Shows detailed package metadata, version, payload size, installed paths and CRC-32 checksum information.
- `vpkg install <pkg|path>`: Installs a package by repository name or directly from a local `.vpkg` file path, validating its CRC-32 checksum before writing to `LBA 168000..188415`.
- `vpkg upgrade [pkg|all]`: Upgrades a single installed package or all upgradable packages (`all` or no argument).
- `vpkg remove <pkg>`: Uninstalls a package from the writable Package Store overlay and reclaims its sectors.
- `vpkg verify`: Recomputes CRC-32 checksums across installed packages in the Package Store and flags any corruption.

### Software Center GUI (vibeupdate)

Run `run vibeupdate` in Terminal (or open it from the desktop launcher) to launch the graphical Software Center built on [VibeUI](22-vibeui.md).

- Browse repository and installed packages, filter by search query and view version and checksum details.
- Install, upgrade, remove and verify `.vpkg` packages with buttons and keyboard navigation instead of Terminal commands.
- Check current kernel update status, pending boot confirmations and snapshot slot health in one window.

> Removing an overlaid package restores any underlying read-only AppFS version cleanly without touching documents in `/home/user`.

## System snapshots and self-updating kernel

VibeOS protects kernel upgrades and system configuration changes with **3 bootable kernel+config snapshot slots** stored on disk starting at `LBA 147456` (`LBA 147456+`).

### Manage bootable snapshots (snapshot)

Use `snapshot` in Terminal to capture, inspect, verify and select bootable system slots:

```
snapshot create
snapshot list
snapshot verify
snapshot rollback
snapshot boot 1
snapshot delete 3
snapshot menu on
snapshot menu off
```

- `snapshot create`: Captures the active kernel image and system configuration into an available bootable snapshot slot (`1`..`3`).
- `snapshot list`: Prints the active system slot and all 3 snapshot slots at `LBA 147456+` with slot status and build details.
- `snapshot verify`: Checks stored integrity checksums for the snapshot slots to confirm they are intact and bootable.
- `snapshot rollback`: Restores a known-good snapshot as the primary bootable system.
- `snapshot boot`: Chooses a snapshot slot (`1`..`3`) to boot on the next restart.
- `snapshot delete`: Clears a snapshot slot so it can be reused for a newer capture.
- `snapshot menu on` and `snapshot menu off`: Controls whether VibeBoot 2.0 pauses at the interactive boot menu on startup or proceeds directly to the default boot target.

### Apply and confirm kernel updates (sysupdate)

Kernel updates arrive as `.vku` update images applied directly inside VibeOS with `sysupdate`:

```
sysupdate status
sysupdate apply /home/user/vibeos-update.vku
sysupdate confirm
```

- `sysupdate status`: Shows the running kernel build, whether an update is awaiting confirmation, the unconfirmed boot-failure counter and snapshot slot readiness.
- `sysupdate apply <path.vku>`: Validates the `.vku` update payload, automatically creates a **pre-update safety snapshot** in one of the `LBA 147456+` snapshot slots, writes the new kernel image and marks the update as pending confirmation for the next reboot.
- `sysupdate confirm`: Marks the newly booted kernel as verified good and clears the pending boot-failure counter so the update becomes permanent.

### Automatic failed-boot rollback

Self-updating is designed so a bad kernel never leaves the VM unbootable:

1. Before writing a new kernel, `sysupdate apply <path.vku>` automatically saves the working kernel and configuration into a pre-update safety snapshot.
2. On the next restart, VibeBoot 2.0 boots the updated kernel while tracking that it has not yet been confirmed.
3. After signing in and verifying that display, input and storage behave normally, run `sysupdate confirm` (or confirm from `vibeupdate`).
4. If the new kernel fails to reach confirmation across **2 unconfirmed boot failures**, VibeBoot 2.0 automatically rolls back to the pre-update safety snapshot on the following start.

> Snapshots guard against faulty updates and configuration regressions inside the virtual disk, but they do not replace a [full VM backup](02-start.md#back-up-the-vm) on the host.

## VibeBoot 2.0 graphical bootloader

When the VM powers on or restarts, VibeBoot 2.0 initializes a full-color **32-bit VBE** graphical boot screen before loading the kernel into memory (see [from power to desktop](16-system.md#from-power-to-desktop)).

### Boot screen layout and live progress bar

- **Hardware spec strip**: Displays a live summary strip of detected hardware, including the active 32-bit VBE display mode, usable RAM reported by BIOS E820 and boot target state.
- **Interactive snapshot rollback selector**: Lists the active kernel (`0`) alongside the 3 bootable kernel+config snapshot slots (`1`..`3`) so you can boot an earlier known-good system before the kernel starts.
- **Live graphical kernel load progress bar**: Draws real-time sector-loading progress across the screen while reading the selected kernel extents from disk.

### Boot menu controls and diagnostic hotkeys

Use the keyboard on the VibeBoot 2.0 screen to pick a boot slot, inspect hardware or toggle startup modes:

- **Up** and **Down**: Move the selection bar between the active kernel (`0`) and snapshot slots `1`..`3`.
- **0**, **1**, **2** and **3**: Select slot `0` (active kernel) or snapshot slot `1`, `2` or `3` directly.
- **Enter**: Boot the selected kernel or snapshot immediately.
- `[V]` **Verbose Debug Logging**: Enables verbose startup logging during kernel initialization so early boot and driver messages are recorded in detail (see [logging, telemetry and debugging](23-ssh-themes-audio.md#logging-telemetry-and-debugging)).
- `[S]` **Safe/Recovery Mode**: Boots VibeOS into Safe/Recovery Mode with conservative startup defaults to diagnose display, configuration or startup problems (see [Troubleshooting](17-recovery.md)).
- `[H]` **High-Contrast Accessibility**: Starts the desktop with [High Contrast](20-studio-apps.md#accessibility-and-2x-loupe) accessibility mode active immediately.
- `[I]` **Hardware & E820 Inspector**: Opens the pre-boot hardware and BIOS E820 memory map inspector to review detected RAM regions and VBE framebuffer parameters before launching the kernel.
- `[R]` **Reboot**: Restarts the virtual machine immediately from the bootloader.

> Run `snapshot menu on` if you want VibeBoot 2.0 to pause at the interactive menu on every boot, or `snapshot menu off` to return to immediate booting.
