# Files and storage

## Find a document

Open Files with F1, then press Alt+H for your home folder, `/home/user`. Alt+D goes to `/Downloads`. Alt+T opens `/Trash`. The latter two folders can be created on first use. A new disk includes `notes.txt` in your home folder.

Click a row or move with Up and Down. Double-click, press Enter or press Right to open the selection. Backspace or Left takes you to the parent folder. Click Name or Size to sort. Click the same heading again to reverse the order. Folders stay together.

Ctrl+F filters the current folder by part of a name. Type the text and press Enter. Letter case does not matter. Escape closes the prompt or clears an applied filter. For a search that includes subfolders, run `find / notes` in Terminal.

## Make and rename items

1. Go to the destination folder.
2. Press Ctrl+Shift+N to create a folder or Ctrl+N to create an empty file.
3. Enter a name and press Enter. Escape cancels the prompt.
4. Select the item and press Ctrl+R to rename it. Type to replace the selected name. Ctrl+A selects the whole name again.

Names use up to 27 bytes. Choose a name other than `.` or `..` and leave out `/`, `\`, `:` and `*`. Names that differ only by case refer to the same item. A name prompt takes one name. To work with a full path, use [Terminal](06-terminal.md).

## Copy or move

Select a file and press Ctrl+C to copy it, or Ctrl+X to move it. Go to another folder and press Ctrl+V. A cut takes effect when you paste. You can cut and paste a folder with its contents. Copy works on individual files. You cannot move a folder inside itself.

Files keeps the source intact when a name is already in use. Choose a different destination or rename one item. For a copy under another name in the same folder, use `cp` with an unused destination in [Terminal](07-commands.md). The shell can overwrite a destination file.

## Trash and restore

Delete moves the selected item to Trash. To undo this, press Alt+T, select the item in the top level of Trash and press Delete again. It goes back to its original folder. If that folder is missing, use Ctrl+X, navigate to a replacement folder and press Ctrl+V. Resolve any name collision before retrying.

Trash still takes space. To free a slot permanently, check the exact path first with `ls /Trash` and remove only the intended file with `rm` in Terminal. Use `rmdir` for an empty folder. These commands bypass Trash and cannot be undone.

## What opens where

- Text opens in [Editor](05-editor.md). To count words, newlines and bytes without changing the file, select it and press Ctrl+I. Open [System](16-system.md) and choose Jobs.
- A file ending in `.htm` or `.html` opens in [Browser](09-browser.md). To change its markup, run `edit PATH` in Terminal.
- Images open inside Files. Use Left and Right to browse other images, and Escape or Backspace to return to the list.
- WAV and MIDI files open in the [music player](12-media.md). Browser downloads and screenshots use the same file size limit as other documents.

## When the disk looks full

VibeFS has 64 entries including the root directory, other folders, preferences and documents. Each file can hold up to 65,536 bytes (64 KiB). A tiny file takes one slot. Free space in a different slot cannot extend a file. Moving an item within VibeFS preserves its slot.

In Terminal run `df` to check free slots, `du /Downloads` for the bytes and file count under Downloads, and `nodes` to see all entries. Large game data, game saves and the read-only application volume use separate storage. See [how storage works](16-system.md) and [recovery](17-recovery.md).
