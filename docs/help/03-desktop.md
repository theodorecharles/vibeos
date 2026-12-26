# Desktop and windows

## Open an app

Press F1 or click the vibeOS button on the taskbar. Type the first letters of the app's name to narrow the list. Move with Up and Down and press Enter, or click a name. Backspace removes a letter. F1, Escape or a click outside the launcher dismisses it.

Each app has one window. Choosing an app again brings its window forward, even if it was minimized or left on the other desk. Browser has tabs for multiple pages. Editor works on one document at a time.

## Arrange windows

- Drag a title bar to move a window. Drag an edge or corner to resize it.
- Double-click the title bar or press F5 to maximize. Repeat to restore the old size.
- Drag the title bar to the left or right edge until you see the preview, then release. Drag to the top edge to maximize. Pull the title bar away again to return to a floating window.
- F7 and F8 snap the active window left and right. F9 tiles the visible windows on this desk. F10 cascades them.
- F6 minimizes the active window. Select its taskbar button to bring it back. Alt+F4 closes it. Save your work when prompted.

To edit a page alongside its preview, open the HTML source with `edit /home/user/page.html` in Terminal. Press F7 in Editor. Open the saved file in Files and press F8 in Browser. Save changes in Editor with Ctrl+S and reload Browser with Ctrl+R.

## Scroll without changing focus

Move the pointer over the window you want to scroll and turn the wheel. You can read Help while keeping your typing focus in Editor. In text windows each notch normally advances three rows. Settings and System move one item at a time. Rapid wheel input adds movement to the current scroll. Move to another window or reverse direction to interrupt it.

## Switch and find windows

Alt+Tab switches among running windows on the current desk in recent-use order. Alt+Shift+Tab goes the other way. F2 and F3 move between visible windows. When an app or dialog has no special use for Escape, pressing it brings up Terminal.

F11 or the narrow button at the right of the taskbar hides the windows on this desk. Repeat to restore them. If a window seems lost, open System, choose Windows, select it and choose Switch. This list covers both desks.

## Two desks

Click Desk 1 or Desk 2 in the taskbar. Ctrl+Alt+Left and Ctrl+Alt+Right switch desks from the keyboard. Hold Shift too to take the active window with you. Both desks share files, clipboard and open applications. Switching desks does not close or duplicate a document.

Inside DOOM, several function keys have game-specific meanings. Use Alt+Tab to leave play before rearranging the desktop. See [game controls](13-doom.md).

## Preferences

Open Settings from F1. Use Up or Down to reach a row, then Enter or Space to activate it. The mouse wheel can reveal rows below the window. Accent cycles Blue, Green, Amber and Purple. Wallpaper cycles Ocean, Forest and Plum. Shadows turns window shadows on or off. Edge snap controls automatic snapping while dragging. Tile windows and Cascade windows change the layout immediately.

VibeOS writes appearance choices to the guest disk. If a preference lasts only until shutdown, check free slots with `df` in Terminal. See [display and refresh](11-display.md) and [volume and playback](12-media.md).
