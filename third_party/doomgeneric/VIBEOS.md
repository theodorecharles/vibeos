# DOOM engine provenance

This directory vendors the C sources and headers from
[ozkl/doomgeneric](https://github.com/ozkl/doomgeneric) at commit
`dcb7a8dbc7a16ce3dda29382ac9aae9d77d21284` (retrieved September 7, 2026).
The upstream source is the original id Software DOOM engine, with portability
and maintenance changes inherited through Chocolate Doom and fbDOOM. It is an
actual software renderer, game simulation, menu system, and WAD loader, compiled
into VibeOS. It is not a recreation, screenshot, web embed, or emulator.

The original id Software release remains available at
<https://github.com/id-Software/DOOM>. Source files retain their authorship and
GPL notices. `LICENSE`, `README.TXT`, and `README.md` are preserved from upstream.
The engine is GPL-2.0-or-later; distributing a linked VibeOS image requires
providing its corresponding source under compatible terms. Game data has a
separate license.

VibeOS changes to vendored source:

- `i_system.c`: `I_Quit` always calls `exit(0)`, which the freestanding adapter
  intercepts at its engine call boundary. Upstream's generic build left the
  process exit inside its disabled original-platform branch.

- `i_sound.c` and `i_sound.h` recognize the native VibeOS sound modules as
  a build option independent of the upstream SDL mixer.

The adapter and freestanding runtime live in `kernel/doom/`; build definitions
are in `kernel/doom/doom.mk`. The native sound adapter uses the HDA driver and a VibeOS integer synthesizer.
The engine build excludes SDL, X11, multiplayer and Dehacked support. The rendering resolution is the original
320 by 200 pixels; VibeOS scales this framebuffer to the display.

## Game data

`scripts/doom-assets.py fetch` downloads **Freedoom 0.13.0**, an independently
created, freely distributable replacement for DOOM's proprietary game data:

- Release: <https://github.com/freedoom/freedoom/releases/tag/v0.13.0>
- Archive: `freedoom-0.13.0.zip`
- SHA-256: `3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59`
- The archive's `COPYING.txt` and credits are extracted alongside the WAD.

Freedoom provides different maps, textures, enemies, and sounds from the
commercial game. To play id Software's original game content, install a legally
obtained `doom1.wad` (shareware), `doom.wad`, or `doom2.wad` instead. Their game
data is not included in the source tree.

## Runtime and storage

The port reserves 64 MiB at physical addresses 32–96 MiB for its coalescing heap;
VibeOS requires at least 128 MiB of RAM. IWAD data is read from the boot disk,
with a last-sector cache, and DOOM's own zone allocator caches game resources.

The asset header is sector 8191: bytes 0–7 are `VIBEWAD1`, followed by little
endian 32-bit byte length, 32-bit data LBA (8192), and a 32-byte terminated IWAD
basename. Asset installation does not overwrite the desktop filesystem or
savegame region.

The persistent save/config region begins at sector 196608 (96 MiB):
sector 0 holds `VIBESAV1`; sectors 1–2 contain sixteen 64-byte entries
(`uint32 used`, `uint32 size`, `char name[56]`). Sixteen 512-sector file slots
follow, each allowing 256 KiB. Save operations report failure if a disk write
fails or a file exceeds its slot. Saves survive reboot and ordinary image
rebuilds that preserve the disk. `make clean` removes the build image and its
stored data. Config files use the same storage.

F12 suspends the engine and releases held keys. Relaunching resumes with the
engine clock adjusted for the time spent on the desktop. The game's Quit menu
releases the engine heap and restores its initial globals so the next launch
starts a fresh engine. The game plays digital effects from DMX lumps, converts
MUS using the vendored engine converter and reads standard MIDI scores with
TinyMidiLoader v0.7. The native integer synth uses up to 18 simultaneous
voices. TinyMidiLoader's Zlib license notice is in its header.
[Upstream source](https://github.com/schellingb/TinySoundFont/blob/a3621a19c6504885cd9583e6e26c35bc954fc8ec/tml.h)

`make test-doom-runtime` executes the exact freestanding runtime as a 32-bit
Linux process, validating allocation/coalescing, WAD reads, saved-file
serialization and deserialization, formatting, and compiler division helpers.
