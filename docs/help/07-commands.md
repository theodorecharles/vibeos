# Command reference

Type these commands in Terminal. Replace uppercase words with your own values. Square brackets indicate optional arguments. Omit the brackets when typing. Quote paths containing spaces. See [Terminal and scripts](06-terminal.md) for worked examples.

## Paths and usage

- `pwd` prints the current folder. `cd [PATH]` changes it. With no path, `cd` goes to the root.
- `ls [PATH]` lists a folder or reports the selected file. `tree [PATH]` indents descendants up to six levels deep.
- `find [PATH [TEXT]]` searches the names in a subtree, ignoring case. Try `find / txt` or `find . draft`. An omitted text matches all names.
- `stat PATH` prints type, path and recorded size. For space used by files within a directory, use `du [PATH]`.
- `nodes` lists occupied filesystem entries. `df` reports file and slot counts, used bytes and capacity. Each VibeFS file has its own 64 KiB limit.
- `sync` flushes pending disk writes. Programs normally write changes as they happen. Sync cannot save an unsaved Editor buffer.

## Create, copy and remove

- `mkdir PATH` makes one folder under an existing parent. `rmdir PATH` removes an empty folder. Leave it with `cd /` first.
- `touch FILE [FILE...]` creates empty files. Existing file contents survive.
- `write FILE [TEXT]` creates or replaces the file. Omitting the text empties it. `append FILE [TEXT]` adds to the end or creates the file. Neither adds a newline automatically.
- `cp SOURCE TARGET` copies a file. Give the full new filename. An existing file at the target can be overwritten.
- `mv OLD NEW` renames or moves an item. Choose a free destination name. You cannot move a folder inside itself.
- `rm FILE [FILE...]` permanently removes the named files. Use Delete in Files instead when you want a chance to restore them. When naming several files, some may have been removed even if the command prints FAILED.
- `format` prints an erase warning. The additional argument `confirm` requests a fresh VibeFS and destroys existing documents and preferences on that volume. Back up the powered-off VM first. Formatting is unnecessary for ordinary cleanup.

## Text and documents

- `cat FILE [FILE...]` displays each file in order. `echo [TEXT]` prints a line.
- `grep [-i] PATTERN FILE` prints lines containing a literal string. Add `-i` to ignore letter case. Put phrases in quotes.
- `head FILE [LINES]` and `tail FILE [LINES]` show the first or last lines. The default is ten.
- `wc FILE` counts newline characters, words and bytes. A final line without a newline contributes words but no newline.
- `hexdump FILE` shows hexadecimal offsets, bytes and printable characters.
- `edit FILE` opens or creates a text document. `saveas NEW-PATH` writes the current Editor document under an unused name and switches to it.
- `open PATH` opens a folder or launches the selected file's viewer. `analyze FILE` counts text in a protected job. See System and choose Jobs for the result.

## Apps and windows

- `apps` and `gui` open the launcher. `files`, `settings` and `system` open their respective windows. `helpapp` and `about` open this guide.
- `browser [URL]` opens Browser, optionally at an address. Try `browser about:vibeos` for the offline guide.
- `doom` starts or resumes the game. `doom window` and `doom fullscreen` select how to present it.
- `snap left`, `snap right` and `snap restore` arrange the active window. `tile` and `cascade` arrange the current desk.
- `screenshot` writes a BMP under `/Screenshots` and reports its location and dimensions.

## Devices and connections

- `video` shows display details. `display` opens the size chooser. `refresh [60|120]` shows or changes the desktop target.
- `perf` reports redraws and recent frame timing. `bench [full] [60|120]` runs a five-second animation. `bench stop` ends it early. `readback` requests a GPU frame read for diagnostics. For a saved image, use `screenshot`.
- `sound` shows output and volume. `sound 40` sets 40 percent. `sound mute`, `sound unmute`, `sound test`, `sound demo`, `sound play FILE` and `sound stop` control playback.
- `net` shows the guest connection. `net auto` enables DHCP. `net manual IP MASK GATEWAY DNS` supplies fixed IPv4 settings.
- `hostclip get` imports text from a supported VMware host. `hostclip put` exports guest clipboard text to the host.

## Programs and development

- `programs` lists packaged programs, resources and active native tasks. `run NAME [ARGS]` starts a program. `stop` cancels the task in Terminal's execution slot.
- `vibe help` prints the language tool's commands. `vibe init NAME` creates a new starter under `/home/user`. `vibe check SOURCE` checks a Vibe source file. `vibe run SOURCE` compiles and runs it in memory. `vibe build SOURCE [OUTPUT]` saves a native executable. See [the Vibe guide](19-vibe.md).
- `cc SOURCE OUTPUT` compiles a small C program to a new file under `/home/user`. See [the compiler walkthrough](14-tools.md).
- `codex help` shows chat, file review and code generation commands. `codex status` checks the optional host connection. `codex cancel` stops waiting for a request.
- `jobcheck fault`, `jobcheck bounds` and `jobcheck loop` deliberately exercise failure handling in the document worker. They can replace the latest diagnostic record. See [protected jobs](08-programs.md#protected-jobs).

## Session and shell

- `uname` identifies the system and build. `uptime` prints seconds since boot. `free` summarizes memory.
- `whoami` prints the current username. `lock` protects the current desktop until the same user signs in. `adduser` lets the administrator create another account. Use an interactive Terminal for both account actions.
- `reboot` restarts the VM. `shutdown` powers it off. Save your work and game first.
- `help` prints the shell overview. `clear` clears the screen. `history` prints recent commands.
- `source FILE` or `. FILE` runs a text script. See [quoting, output and scripts](06-terminal.md#quotes-and-output).
