# VibeOS graphics checks

Run `make test-graphics` to build the image and boot disposable QEMU snapshots.
The test exercises standard VGA and, when KVM and a render node are accessible,
VirGL. No guest files or desktop settings are written to the original disk.

To require both paths and enforce a performance threshold, run

```sh
make image
python3 scripts/test-graphics.py build/vibeos.img --backend all --display sdl --min-ratio .95
```

The default test exercises 60 and 120 Hz and reports both results. Use
`--rates 60` to test just the 60 Hz target. The optional `--min-ratio .95`
requires at least 57 host-timed redraws per second at 60 Hz and 114 at 120 Hz.
On Wayland it applies the same threshold to QEMU buffer submissions.
Machine load, graphics hardware, resolution and the QEMU display driver affect
the results. Keep these fixed when comparing builds.

## Workloads

In the guest Terminal, `bench 60` and `bench 120` animate the active
window for five seconds. The GPU can move resident textures and reuse
unchanged content. The default script runs these commands on a fresh boot
with Terminal in front of Files and System.

Use `bench full 60` or `bench full 120` to force fresh painting of the
entire desktop on every frame. Pass `--full` to run this workload from
the host. The report includes `presented_kib`, the guest's count of
submitted pixel data in KiB. VirGL counts background and window uploads.
Standard VGA copies only changed tiles. This counter excludes protocol
overhead. For example, to test the heavier workload separately, run

```sh
python3 scripts/test-graphics.py build/vibeos.img --backend virgl --full --output build/graphics-full
```

## Display paths

- `--backend vga` uses QEMU standard VGA with KVM or TCG. It verifies the
  guest fallback and captures the final image through a private VNC socket.
- `--backend virgl` requires KVM, `qemu-system-x86_64` with
  `virtio-vga-gl`, and access to the host GPU. Use `--rendernode` to
  override `/dev/dri/renderD128`. The test fails on a guest fallback and
  requires per-window GPU layers with at least 128 MiB of guest RAM.
- `--display sdl` and `--display gtk` use the respective QEMU OpenGL
  frontends on a private headless Sway output configured for 120 Hz at the
  guest resolution. These paths require `sway`, `swaymsg`, `grim`, and a
  Wayland-capable build of the selected frontend. Each invocation uses a
  temporary home and runtime directory. The script connects only to the
  private compositor and captures its output.
- `--display egl` uses EGL headless with a private Unix VNC socket.
  QMP screendump can return `no surface` for native GL textures. This test
  reads the VNC display listener instead. On this host, QEMU 11.1.3 and
  Mesa 26.3.1 crashed in EGL cleanup after QMP quit, even with a standard
  VGA guest. The test records the exit status and fails if QEMU exits
  abnormally. SDL and GTK exited cleanly here.

The default VirGL display is SDL when the three Wayland utilities are
available, otherwise EGL. The test uses 256 MiB of guest RAM unless
`--memory` is specified. QEMU receives no guest network device.

## Reading the report

`build/graphics-test/results.json` contains measurements for each run.
Use `--output` to keep separate reports. Each backend directory includes
the guest serial log, QEMU stderr, and PPM images of the desktop, launcher,
moving window and restored desktop. The checks reject a blank or stale
image, large black rectangles, a launcher outside the expected lower-left
region, an incorrect resolution, missing movement or a missing VirGL
perspective change. At 800 pixels wide and above, still captures must
also include the light content panels of both Files and System.
The final command checks that Terminal still accepts input.

| Field | Meaning |
| --- | --- |
| `frames`, `elapsed_ms`, `fps_x10` | Guest redraw count, PIT time and guest FPS in tenths during the five-second animation |
| `work_ms`, `max_ms`, `missed` | Total and longest guest rendering time and skipped guest frame slots |
| `host_fps` | Guest redraw count divided by host monotonic time from sending Enter until the complete result line arrives |
| `wayland_buffers`, `wayland_hz` | QEMU buffer attachments to its busiest Wayland surface and attachments per wall second, when available |
| `drm_engine_ms` | Changes in per-client GPU engine time from QEMU's Linux fdinfo, deduplicated across shared descriptors. An empty map means no advancing counters were observed |
| `motion_fraction` | Fraction of sampled pixels that changed between the start and sweep captures |
| `edge_delta_px` | Difference between the heights of the projected top edge at one-quarter and three-quarters of the image width for each of three captures |
| `qemu_exit` | Exit status after the test requests QEMU shutdown |

Timing includes the three screen captures. A host frontend may coalesce
redraws or attach duplicate buffers. The virtual display and these counters
cannot establish physical monitor refresh, absence of tearing, input latency
or sustained performance in other applications.

## Sample measurements

Guest build `d68b61a9d846` ran under QEMU 11.1.3 with KVM, one vCPU,
512 MiB of guest RAM and VirGL per-window textures. The host used an AMD
Ryzen AI 9 HX 370 with Radeon 890M graphics. QEMU used SDL OpenGL on the
isolated 120 Hz Sway output. Each cell reports QEMU Wayland buffer
attachments per wall second from a single five-second run. The count of
attachments matched the guest redraw count in each case.

| Workload | 60 Hz target | 120 Hz target | Missed guest slots at 120 Hz |
| --- | ---: | ---: | ---: |
| 1280×800 cached motion (`build/accelerated/proof-cached/results.json`) | 59.92 | 119.90 | 0 |
| 1280×800 full repaint (`build/accelerated/proof-full/results.json`) | 59.93 | 119.88 | 0 |
| 1920×1080 cached motion (`build/fullhd/proof-cached/results.json`) | 59.97 | 119.84 | 0 |
| 1920×1080 full repaint (`build/fullhd/proof-full/results.json`) | 59.94 | 119.80 | 0 |

The guest completed 300 and 600 frames in each workload. QEMU exited
cleanly on all four runs. In the full HD repaint test, the host recorded
418 ms and 772 ms of AMD graphics engine work at the respective rates.
The longest guest frame in the 120 Hz full HD repaint run took 8 ms.
Earlier tests also showed occasional misses under load. A separate GTK
OpenGL trial at 1280×800 produced about 60 Wayland buffer attachments per
second while VibeOS counted 120 redraws per second. This difference is why
the test measures the host display path independently.

To exercise the complete desktop, run the commands below after fetching the
pinned Ladybird checkout. The first test uses ImageMagick to convert screen
captures to PNG. It opens the local guide in the HTML worker, switches
workspaces, requests a guest screenshot, changes display mode and rolls back.

```sh
make -j8 ladybird-image
python3 scripts/test-desktop-gl.py build/accelerated/vibeos.img
make -j8 BUILD_DIR=build/fullhd VIDEO_WIDTH=1920 VIDEO_HEIGHT=1080 ladybird-image
python3 scripts/test-graphics.py build/fullhd/vibeos.img --backend virgl --display sdl --memory 512 --full --min-ratio .95 --output build/fullhd/proof-full
```
