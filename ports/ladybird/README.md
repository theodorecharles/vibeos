# Ladybird HTML worker for VibeOS

`/bin/lady` is a freestanding VibeOS ELF64 application. It builds selected
[Ladybird sources at 6e83f826ac7abfa17e8ae58b740fa85a51389170](https://github.com/LadybirdBrowser/ladybird/tree/6e83f826ac7abfa17e8ae58b740fa85a51389170).
The [build report](../../docs/LADYBIRD.md) covers browser controls, the
feature matrix, earlier test results and the separate attempt to build
the full upstream application. The [BSD license](../../docs/LADYBIRD-LICENSE.txt)
ships at `/share/ladybird/LICENSE`.

## Build and try it

From the repository root, fetch the pinned checkout once. The remaining
commands build from local sources using installed tools.

```sh
make ladybird-source
make -j8 ladybird-image
make run-ladybird
```

Open Browser and press **Ctrl+H** for the offline guide. Use **Ctrl+L**
to navigate and **Ctrl+P** on HTML to switch between the LibWeb view
and the classic reader. In Terminal, `run lady` parses a built-in example.
`run lady /Downloads/page.html` prints the text of a saved page. This
command-line path omits scripts, subresource requests and interactive
layout. Browser uses a separate rendering entry point.

To rebuild the worker alone, use `make -j8 BUILD_DIR=build/ladyport lady`.
The result is `build/ladyport/appdir/bin/lady`. Run
`make -j8 BUILD_DIR=build/ladyport ladybird-image` to package the worker,
fonts, license and optional 32-bit entity matcher into a bootable image.
Use a dedicated build directory so the ordinary desktop keeps its own
application volume.

The worker needs an x86-64 host, a C++23 compiler, simdutf headers for
AK, host ICU development headers and `libicuuc`, Rust edition 2024 with
x86-64 `core` and `alloc`, Python 3 and the VibeOS tools. The optional
matcher has [extra toolchain requirements](../../docs/LADYBIRD.md#optional-32-bit-named-references).
No Cargo packages or host fonts are downloaded.

## Source boundaries

- [prepare.py](prepare.py) stages LibWeb under the build directory, invokes
  the upstream HTML parser's `build.rs` to generate tag, attribute and
  entity tables, and adapts the modules to Rust `no_std`. It selects the
  standalone tag names, omits C++ owning-string conversions, uses an ordered
  map for insertion redirection and a vector for CSS escapes. The original
  checkout stays intact. [lib.rs](lib.rs) provides type aliases,
  single-threaded spare buffers and the allocator interface.
- [document.rs](document.rs) implements LibWeb's `TreeHost`. The upstream
  HTML tokenizer and tree builder populate a process-local tree. Traversal
  respects implied elements, reparenting and detached template content.
  [The LibURL port](url/) resolves HTTP(S) references against the document
  address and base element. [links.cpp](links.cpp) applies AK string
  operations and LibHTTP's restricted-port list.
- [resources.rs](resources.rs) discovers linked CSS, external classic
  scripts and images on connected nodes. It considers up to 512 candidates,
  deduplicates by kind and URL, and requests up to 32 same-origin resources.
  The [kernel queue](../../kernel/net/resources.inc) checks each target,
  including redirect destinations. Transfers are sequential, with up to
  four redirects, eight seconds per item and twenty seconds per batch.
  The active view holds up to 16 MiB of decoded resources. The worker
  limits attached text to 2 MiB, including repeated references.
- [The LibJS bridge](js/README.md) stages Ladybird's Rust parser, AK zone
  and hash code, and generates Unicode identifier ranges with host ICU.
  [scripting.rs](scripting.rs) interprets a subset of the resulting
  syntax tree. Classic scripts run after HTML parsing. The interpreter
  dispatches load callbacks and replays recorded clicks. Each render has
  budgets of 48 source units, 32 KiB of source, 24,000 evaluation steps,
  512 writes and 48 levels of call depth. Scripts have no direct file,
  socket, timer or dynamic script-loading interface. The upstream JavaScript
  VM and bytecode compiler are outside this build.
- [style.rs](style.rs) consumes LibWeb CSS tokens and uses a
  [generated LibGfx color table](style/colors.py). VibeOS resolves selected
  declarations, specificity, inheritance, root variables and width media
  queries. [layout.rs](layout.rs) lays out blocks, inline text, lists,
  images, simple table and flex rows and [form fields](forms.rs). The
  [desktop painter](../../kernel/net/paint.inc) draws the resulting records
  using the [VibeOS glyph atlas](../../scripts/browser-font.py).
  [Kernel form handling](../../kernel/net/forms.inc) keeps live user edits
  separate from script input and handles submission.
- [main.cpp](main.cpp) supplies system calls, allocation and memory
  routines. The executable links statically. Each launch has one thread
  and one private heap. An allocation failure, assertion or panic terminates
  the worker. The kernel also enforces time and syscall budgets.

## Worker protocol

Browser launches `lady /dev/page` with a restricted set of file services.
The [kernel adapter](../../kernel/net/libweb.inc) checks the owner against
the active tab on each read. It revokes access on navigation, tab changes
or window closure. Ordinary filesystem access is unavailable to this worker.

| Resource | Contents |
| --- | --- |
| `/dev/page` | Up to 128 KiB of HTML, read in chunks of at most 64 KiB. Malformed UTF-8 uses the replacement character. |
| `/dev/base` | Document address, at most 511 bytes. |
| `/dev/view` | Little-endian 32-bit words for viewport width, zoom and up to 64 click handles. Layout clamps width to 160–1,920 px and zoom to 1 or 2. |
| `/dev/res/00` through `/dev/res/31` | Available CSS or script text, or two 32-bit image dimensions. The kernel retains the pixels. Unavailable IDs return `-VIBE_ENOENT`. |

The first layout can return resource requests. When the queue finishes
with at least one successful response, Browser launches the worker again
with those assets available. Resizing, zooming and scripted actions also
start fresh passes. There is no persistent JavaScript heap across passes.

The interactive output starts with `VBL1`, a little-endian 32-bit title
length and up to 99 title bytes. Each record has a 40-byte header followed
by the indicated payload. The packed field order is
`kind, flags, font_px, radius` (four bytes), `x, y, width, height` (signed
32-bit), `foreground, background` (unsigned 32-bit), `link, id` (unsigned
16-bit), and `action, payload_length` (unsigned 32-bit). Record kinds
1 through 7 denote a rectangle, text, image, control, link, end marker
and resource request. The end marker carries the page height.

The [decoder](../../kernel/net/rich.inc) bounds the frame at 1 MiB and
checks record sizes, coordinates, colors, references and payloads. It
allows at most 14,000 paint commands, 128 links, 64 controls and 128 KiB
of selectable text. Pending and displayed frames occupy separate buffers.
The renderer can keep painting the previous frame during parsing.

If no viewport is available, the worker can emit a compact reader stream
of up to 131,071 bytes. Bytes 1, 2 and 3 frame a resolved URL and label.
Bytes 4 and 5 wrap headings. The receiver strips these markers and validates
the resulting offsets. Ordinary Terminal output is plain text.

## Tests

```sh
make -j8 BUILD_DIR=build/ladyport test-lady test-liburl test-libjs
make -j8 BUILD_DIR=build/ladyport test-lady-guest
python3 ports/ladybird/guest.py build/ladyport/vibeos.img --accel tcg
make test-libweb
make test-libweb-dual
make test-browser-rich
```

Host tests link the guest parser archives and check ELF layout, HTML,
URLs, CSS, glyphs, the LibJS parser and interpreter, layout records and
click replay. The command-line guest test checks local files, script
suppression, a named reference, inline CSS and misplaced table text.
The browser suites use local HTTP fixtures and disposable disks to test
interactive links, concurrent app slots, asset transfer, form submission
and visible page output.
