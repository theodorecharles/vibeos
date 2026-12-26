# DOOM and Freedoom

## Launch a game

Open DOOM from F1 or enter `doom` in Terminal. The first launch normally uses fullscreen. Run `doom window` for a resizable window or `doom fullscreen` for the whole guest display. Press Escape to open the game menu. Use the arrows and Enter to select a new game and difficulty.

The engine needs game data called an IWAD and at least 128 MiB of guest memory. The packaged game uses Freedoom data. Your desktop display can be larger than the game's original 320 by 200 image. The engine scales the picture and runs its simulation at 35 updates per second. A faster desktop target does not change that simulation rate.

## Play

- Use the arrows to move and turn. W and S move forward and backward. A and D strafe.
- Hold Shift to run. Use Ctrl to fire and Space or E to open a door or use a switch.
- Number keys 1 through 7 select weapons. Tab toggles the automap.
- Escape opens the game menu. F4 opens the game sound controls. Adjust effects and music there and check the guest master volume if needed.

## Save and leave

Press F2 to save during play. Select a slot, enter a description and confirm. F3 opens the load menu. Pick the intended slot carefully when saving again. Game saves and game configuration use disk space separate from VibeFS. Copy the whole powered-off VM to back them up.

F11 changes between fullscreen and a resizable desktop window. Alt+Tab switches to another window and pauses play. Selecting the game from the taskbar or clicking its window resumes it. The window keeps the last frame while inactive.

F12 suspends play and sound and returns to the desktop. Open DOOM again to resume. Suspension lasts only for this session. Save with F2 before restarting or shutting down.

To end the game and release its memory, press F10, then Y at the confirmation. Closing the game window also asks whether to quit. You can start a fresh game later and use F3 to load a save.

## Missing game data

An image built without an IWAD can still run the rest of the desktop. Game data needs to be installed into its dedicated disk area. A file copied into Downloads will not install it.

From a source checkout, power off the VM and back up its disk first. On the host, `make doom-image` prepares the default build with Freedoom. It can fetch game data. To use an existing compatible IWAD you own, supply `WAD=/absolute/path/doom.wad`. Use the same build directory as your VM. Check which disk will be updated before running a host image command.

If there is no sound, leave play, check [master volume and output](12-media.md#set-the-volume), then return to the game and check F4.
