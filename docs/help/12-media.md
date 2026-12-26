# Pictures and sound

## Capture the desktop

Arrange your windows, then press Ctrl+Alt+S. Files opens with the saved bitmap selected in `/Screenshots`. To keep your current windows in place, run `screenshot` in Terminal. The command prints the path and saved dimensions.

The capture uses a 256-color BMP. It keeps the display resolution if the compressed picture fits in one 64 KiB VibeFS file. Busy images can be scaled down. If saving fails, check free slots with `df`. The first capture can need two free slots for the folder and file.

A screenshot can include document text, prompts, addresses and other private details. Check the image in Files before sharing a disk copy.

## View pictures

Files recognizes BMP, PNG, JPG and JPEG filenames. Open an image and press 0 to fit the window, 1 for actual size or 2 for double size. Left and Right select neighboring images in the folder listing. Escape or Backspace returns to the list.

BMP support covers uncompressed 24-bit and 32-bit RGB and supported RLE8 images. PNG and JPEG previews require at least 104 MiB of guest RAM. A decoded picture must be at most 4,096 pixels on either side and 524,288 pixels in total. A compressed file can be small while its decoded image is too large. Two image previews can be in use at once. Close a preview before retrying.

## Set the volume

Click the clock in the upper right or press Alt+Q. Drag the volume slider, use `+` or `-` for five-point changes, or press M to toggle mute. Scrolling over the speaker in the bar also adjusts volume.

Open Settings and use Down to select Master volume. Left and Right change it in ten-point steps. Mute output is separate from volume. Test sound plays a short pair of tones when an output device is available, volume is above zero and mute is off. Volume and mute are saved to the guest disk.

In Terminal, run these one at a time to check your output.

```
sound
sound 40
sound unmute
sound test
```

## Play a file

Open a `.wav`, `.mid` or `.midi` file in Files. The Music player row in Settings lets you stop and replay the selection. To hear the included Blue Hour demo, run `sound demo`. Use `sound play /Downloads/song.mid` for your own file or `sound stop` to end playback.

Browser can play a supported audio response directly with Play or Ctrl+P. Closing that tab or navigating away ends its playback. Closing Settings or starting DOOM can also stop desktop audio. Starting another item replaces the current one.

## Supported sound

- The guest uses HD Audio stereo output. Test the host's volume and audio routing if the guest detects a device but remains silent.
- WAV files need uncompressed PCM samples, 8 or 16 bits, one or two channels and a sample rate from 1 to 96 kHz.
- MIDI files need quarter-note timing. The guest synthesizes notes locally and requires at least 128 MiB of VM memory for MIDI playback.
- The player accepts up to 64 KiB per file. Compressed audio streams, microphone recording and video playback are unavailable.

A host QEMU session can use a silent audio backend. From a source checkout, a supported PulseAudio backend can be selected with `AUDIO_BACKEND=pa` on the host launch command. See [troubleshooting](17-recovery.md).
