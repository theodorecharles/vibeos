# Editor and clipboard

## Start a document

Open Files, press Alt+H, then Ctrl+N. Give the file a name, such as `ideas.txt`. Press Enter to create it and Enter again to open it. You can also enter `edit /home/user/ideas.txt` in Terminal. The command opens an existing file or creates one if its folder exists. Save any current draft before creating a new document this way.

The active document's path identifies where Ctrl+S will write. Check the path before editing. Editor opens plain text up to 64 KiB. It rejects binary control characters. Use Terminal's `hexdump PATH` to inspect binary data.

## Edit and select

- Click to place the caret. Drag across text or hold Shift while pressing the arrows to select it. Ctrl+A selects everything.
- Home and End move to the start and end of the line. Add Ctrl to jump to the document boundaries. Add Shift to extend a selection.
- Enter inserts a new line. Tab inserts four spaces. Backspace removes the character before the caret, Delete removes the next one. Either removes a selection.
- Scroll the mouse wheel to read elsewhere without moving the caret. Moving or typing brings the caret back into view.
- Ctrl+C copies, Ctrl+X cuts and Ctrl+V pastes. Typing or pasting replaces the selection.
- Ctrl+Z undoes a recent edit. Ctrl+Y or Ctrl+Shift+Z redoes it. Editor keeps up to 16 recent states for the current document. Opening another document starts a new history.

Keyboard input is designed for printable US keyboard characters. Editing multibyte text can split a character. Keep a copy of imported text if you need to preserve its original encoding.

## Find text

Press Ctrl+F. A short selection can supply the search text. Type a replacement search term or press Enter to use the current one. Enter finds the next occurrence and Shift+Enter finds the previous one. Search ignores letter case and wraps around. Escape returns to the document with the found text selected. You can type to replace that occurrence.

## Save or keep both versions

Press Ctrl+S or F4 to save. When closing a changed document or opening another, choose Save, Discard or Cancel. Tab or the arrows move through the choices and Enter confirms. Escape cancels the decision. Discard loses the draft.

If another app changed the file on disk, Editor checks the saved version and stops before overwriting it. A missing or renamed path can also prevent a save. Keep Editor open. Switch to Terminal and run the following with a new, unused filename.

```
saveas /home/user/ideas-copy.txt
```

A successful Save As makes the new file your active document. The other file remains intact. If the command fails, check the folder and free slots with `ls /home/user` and `df`. See [save problems](17-recovery.md).

## Move text between apps

Browser, Editor, System and Terminal share the guest text clipboard. For example, select Copy system report in System. Open a new file in Editor, press Ctrl+V, review the details and save. Copying a file in Files uses a separate item selection.

In Terminal, Ctrl+Shift+C copies the current command. With an empty line it copies retained output. Ctrl+V inserts text with line breaks converted to spaces. Read a pasted command before pressing Enter. For copying text to or from a VMware host, see [host clipboard](10-network.md#host-clipboard).
