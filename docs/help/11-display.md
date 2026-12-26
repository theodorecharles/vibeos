# Display and graphics

## Choose a size

Open Settings, move down to Display size and activate it. You can also run `display` in Terminal. Use Smaller and Larger to cycle through the available sizes. Choose Try to preview one. If it looks right, select Keep within 12 seconds.

Use the arrows or Tab to choose a button, then Enter to press it. Escape during the preview restores the previous mode. If the new screen is unreadable, wait for the automatic rollback.

The built-in choices are 640 by 480, 800 by 600, 1024 by 768, 1280 by 720, 1280 by 800, 1600 by 900 and 1920 by 1080. A driver or VM can reject a size. A BIOS-only display stays at its boot resolution. VibeOS supports one display.

In VMware Workstation, enable Autofit Guest under View and Autosize to try automatic resizing. Ctrl+Alt+Enter toggles Workstation fullscreen. Ctrl+Alt releases the guest keyboard and mouse. When a shortcut is intercepted by your host, use the guest's on-screen buttons.

## Choose a refresh target

Settings includes a Desktop target row. Activate it to switch between 60 and 120 Hz. In Terminal use `refresh` to check the current selection, `refresh 120` for the higher target and `refresh 60` to return to the default. VibeOS remembers the target on a writable disk.

The target controls how often the guest attempts frames while something changes. An idle desktop sleeps instead of repainting continuously. A low idle reading in `perf` is expected. At 60 Hz there are about 16.7 milliseconds per frame. At 120 Hz there are about 8.3 milliseconds.

Host scheduling, virtual hardware, screen size, compositor and physical monitor all affect what you see. A 120 Hz target cannot make a 60 Hz monitor show 120 distinct frames each second.

## Choose a display driver

Run `video` or open System to identify the active path.

- VirGL on a compatible QEMU VirtIO GPU composites window textures, transparency, glass blur, highlights and the 3D desk transition. The CPU paints application text and controls. Try Ctrl+Alt+Right to change desks.
- VMware SVGA II can accelerate 2D screen updates and copies through a command queue. It uses a different graphics path from VirGL.
- QEMU standard VGA and BIOS framebuffer modes provide software display fallbacks. They can require more CPU time for movement or large redraws.

To try VGA from a prepared source checkout, shut down the VM. Run this command on the host in the source folder. It selects the accelerated build directory so you stay on that guest disk.

```
make BUILD_DIR=build/accelerated WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1 run
```

## Measure a busy desktop

Arrange the windows you want visible, then type `bench 60` in Terminal. For about five seconds the desktop moves cached windows. After it completes, type `perf`. Compare with `bench full 60`, which repaints and uploads the visible layers every frame. Repeat with `120` to request the higher rate during the measurement.

The reported frame rate measures work in the guest. Missed frames indicate the guest fell behind the requested schedule. Peak time is the slowest measured frame. These numbers do not directly measure monitor refresh or tearing. Press Escape or type `bench stop` to stop early.

If motion is uneven, try a smaller display, fewer visible windows or 60 Hz. Keep the VM's host graphics acceleration and hardware virtualization enabled where available. See [display troubleshooting](17-recovery.md).
