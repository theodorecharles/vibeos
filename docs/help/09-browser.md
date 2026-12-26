# Browser

## Your first page

Open Browser from F1. Press Ctrl+H for the offline guide. This is also available as `about:vibeos`. In the LibWeb view, try the Count a click button. It changes text on the page without a network request.

Press Ctrl+L to edit the address. Type `https://example.com/` and press Enter, or type a search phrase to send it to DuckDuckGo Lite. Up and Down recall addresses. Ctrl+V pastes text. Press Ctrl+L again if a page field is taking your keystrokes.

Click a link, or press Tab and Enter. Ctrl+click opens a link in another tab if one is free. Alt+Left and Alt+Right go back and forward. Ctrl+R requests the current page again. Use Stop during a transfer to cancel it. If you just submitted a form, check the result before trying again.

## Tabs, bookmarks and history

- Ctrl+T opens a tab, Ctrl+Tab cycles tabs and Ctrl+W closes the current tab. Up to three tabs share a transfer queue. Switching apps does not stop an in-progress download.
- Ctrl+D saves a bookmark. Ctrl+B reopens the latest one. Ctrl+Shift+B shows up to 12 bookmarks. Select a row with Up or Down, press Enter to open it or Delete to remove a bookmark. Escape closes the panel.
- Ctrl+Y displays the current tab's history. Each tab can keep 12 addresses. Returning after a restart restores addresses and positions. Reload a recovered address to fetch it.
- Ctrl+Shift+Delete clears navigation history across tabs and removes in-memory cookies. Bookmarks and already downloaded files have separate controls. Remove those individually if needed.

A saved address can contain a search phrase or GET form values. Review URLs before bookmarking or sharing them. See [network and privacy](10-network.md).

## Read and search

Use the wheel, arrows or Page Up and Page Down to scroll. Ctrl+F opens Find. Enter advances to a match. Escape returns to the page. For a text page, press `+` or `=` to enlarge the text to 200 percent or `-` to return to normal size. This choice persists on a writable disk. Leave a text field first.

Click text and Shift+click another position to mark a range for Ctrl+C. Ctrl+A selects all page text outside an editable field. The guest clipboard holds 64 KiB. With no selection, Ctrl+C can copy the page text. Paste in Editor with Ctrl+V. Editing and clipboard input are limited to the characters VibeOS supports.

With the HTML worker installed, Ctrl+P on HTML switches between the LibWeb view and the simpler classic reader. Try the classic reader if a page is difficult to read or its layout fails. In that reader, images can appear as links and form handling is limited to basic single-field GET requests.

## Fill in a form

In the LibWeb view, click a field or press Ctrl+G for the first editable field. The current value is selected on focus. Start typing to replace it, or press End before typing to append. Left, Right, Home, End, Shift selection, Ctrl+A and clipboard editing work in text fields. Passwords are masked and cannot be copied from the field.

- Tab and Shift+Tab move between links, actions and enabled, visible controls. Escape leaves the field.
- Click or press Space on a checkbox or radio control. A radio button selects one choice in its group.
- Click a single-choice list to cycle options. Up and Down change the selection when focused.
- Enter in an ordinary text field submits. In a multiline area Enter adds a line. Ctrl+Enter submits from the area.
- A Reset button restores the original field values. Submit sends the current named values, including hidden fields and checked controls. A missing required field can stop submission.

Forms use URL encoding. GET places data in the address. POST can send up to 4,096 encoded bytes to the same origin. An origin is the exact scheme, host and effective port. Nonempty passwords require same-origin HTTPS POST. HTTPS forms cannot submit to plain HTTP. If a server asks to redirect a POST using status 307 or 308, Browser stops before sending the data again. Uploads, multipart forms and multiple-selection lists are unsupported. Avoid using this experimental browser for sensitive accounts.

## Save a response

Press Ctrl+S after a successful transfer finishes. The response goes to `/Downloads`. Choose Files in Browser or open Files and press Alt+D to find it. Rename a conflicting file and try again. A downloaded HTML file contains the page source. Companion images, scripts and styles are separate requests.

A standalone PNG or JPEG can be viewed at fit, actual or double size with 0, 1 or 2. On a WAV or MIDI response, Play or Ctrl+P starts or stops the player. See [media formats](12-media.md).

## Open your own page

Use Files to open a saved `.html` or `.htm` file. You can also enter `file:///home/user/page.html` in the address bar. This path refers to VibeFS. To edit the same file, run `edit /home/user/page.html` in Terminal. Save, switch back to Browser and reload. Page links cannot silently open arbitrary guest files.

## What this browser supports

VibeOS builds an HTML worker from Ladybird components, including LibWeb, LibURL and the LibJS syntax parser. VibeOS supplies the browser interface, networking, layout, drawing, form interaction and a limited script environment. This build runs a subset of web pages. It does not include the full upstream Ladybird application.

The richer view supports styled text, links, lists, simple tables and flex rows, images, controls, spacing, backgrounds and rounded borders. Complex positioning, grid, advanced scripts, video and many modern web applications can fail or look different. Text uses a limited font. Unsupported characters can appear as placeholders.

Scripts can change text and handle simple clicks, as shown by the offline guide. A limited interpreter reads LibJS syntax trees. It has no timers, dynamic script loading, arbitrary network requests or direct file access. Entered field values stay in the browser view, so scripts expecting live edits may read the initial value. After 64 recorded script actions, reload the page to start over. Reloading can clear unsent changes.

Important limits include a 511-byte address, 128 KiB per decoded response and 64 KiB per saved file. A rich page can have up to 128 links, 64 controls and 32 same-origin resources. A field holds up to 511 bytes and a single-choice list up to 24 options. Pages with too many elements or deeply nested content can be incomplete. Try [connection troubleshooting](17-recovery.md) if a page fails.
