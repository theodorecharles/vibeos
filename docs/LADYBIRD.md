# Ladybird source integration

VibeOS Browser runs `/bin/lady`, a native x86-64 worker built from the
[official Ladybird tree at 6e83f826ac7abfa17e8ae58b740fa85a51389170](https://github.com/LadybirdBrowser/ladybird/tree/6e83f826ac7abfa17e8ae58b740fa85a51389170).
It uses Ladybird's LibWeb HTML parser and CSS lexer, LibURL, the LibJS
parser, AK utilities, LibHTTP port checks and LibGfx color names. VibeOS
provides the window, network stack, script interpreter, DOM operations,
style cascade, layout, forms and painting. The full upstream Ladybird
desktop application, WebContent process, JavaScript VM and compositor
remain unported.

## Build and open Browser

The host needs the usual VibeOS build tools, Python 3, Git with
`clone --revision`, a C++23 compiler, simdutf headers, ICU development
headers and `libicuuc`, and Rust with edition 2024 support and x86-64
`core` and `alloc`. The 32-bit matcher also needs Clang and the Rust
target described below. From the VibeOS root, run the following commands.

```sh
make ladybird-source
make -j8 ladybird-image
make run-ladybird
```

Only `ladybird-source` fetches code. It checks the revision of an existing
`build/ladybird-src` checkout and reuses it unchanged. The build uses no
submodule, Cargo package or vcpkg downloads. Set `LADYBIRD_SRC` in the
environment to use a different checkout of that revision. The build
installs [Ladybird's BSD license](LADYBIRD-LICENSE.txt) at
`/share/ladybird/LICENSE`.

The default output is `build/accelerated/vibeos.img`. `run-ladybird` uses
QEMU with virtio-vga-gl and an OpenGL display. On a host without that
display path, use the ordinary VGA backend with the same feature flags.

```sh
make BUILD_DIR=build/accelerated WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1 run
```

Use an x86-64 CPU with NX and SSE2. A 512 MiB guest allows the HTML worker
and a Terminal application to run concurrently. At 256 MiB they share one
slot. The [HTTPS client](../kernel/net/tls.c) requires a valid VM clock
and CPU support for RDRAND.

After signing in, open Browser and press **Ctrl+H** for the offline
guide at `about:vibeos`. Press **Ctrl+L** to enter an address or search.
Files opens `.html` and `.htm` documents in Browser. A path such as
`file:///Downloads/page.html` works in the address bar.

| In Browser | Action |
| --- | --- |
| Ctrl+P on HTML | Switch between the LibWeb view and classic reader. |
| Ctrl+T, Ctrl+Tab, Ctrl+W | Open, switch and close tabs. Up to three tabs are available. |
| Ctrl+Y, Alt+Left, Alt+Right | Show the current tab's history, go back or go forward. |
| Ctrl+D, Ctrl+Shift+B | Bookmark a page or show bookmarks. |
| Ctrl+F, Ctrl+G, Tab | Find text, focus a form or move to the next interactive item. |
| + or - with the page focused | Enlarge the text or return to normal size. |
| Ctrl+S | Save the response in Downloads, subject to the VibeFS file limit. |
| Ctrl+Shift+Delete | Clear navigation history and the in-memory cookie jar. |

For plain text, enter `run lady` in Terminal to parse a built-in example or
`run lady /Downloads/page.html` to read a file. The Terminal path skips
scripts and external resources. Browser can evaluate inline scripts in
local HTML. Local documents cannot request external page resources.

## Feature and limit matrix

| Area | Available in the LibWeb view | Boundaries |
| --- | --- | --- |
| HTML | Upstream tokenizer, tree builder and named references. UTF-8 with replacement for malformed input. | 128 KiB per HTTP response, both before and after decompression. No embedded frame browsing. |
| Networking | Guest HTTP, TLS 1.2, redirects, chunked bodies, gzip and deflate. | One transfer at a time. Up to 16 memory-only cookies scoped by scheme, host, port and path. No script cookie API. |
| Linked assets | Stylesheets, classic scripts and PNG or JPEG images resolved against the page and its base URL. | Same-origin HTTP(S) only, 32 unique kind/URL pairs, 16 MiB decoded cache for the active view. Images are limited to 524,288 pixels and 4,096 per side. |
| CSS | Inline, embedded and linked declarations, specificity, inheritance, `!important`, selected root variables, descendant and child selectors, width media queries, colors and typography. | Up to 512 rules. Selectors, properties, units and media expressions are subsets. |
| Layout | Wrapped inline text, blocks, margins, padding, borders, rounded corners, lists, basic table and flex rows, scaling and two zoom levels. | Simplified geometry without a full CSS grid engine. Fonts use the VibeOS glyph atlas with limited Unicode coverage. |
| JavaScript | Ladybird LibJS parses classic scripts. VibeOS evaluates selected functions, loops, objects, arrays, DOM queries, text and style changes, load events and click handlers. | A render shares 32 KiB of source and 24,000 evaluation steps. Up to 64 clicks are replayed. No modules, timers, `fetch`, `eval` or general Web APIs. |
| Forms | Text, password, textarea, hidden, checkbox, radio, single-select, submit and reset controls. URL-encoded GET and POST with required-field checks. | Up to 64 controls, 128 options total, 4 KiB POST body. POST must be same-origin. Nonempty password fields require HTTPS POST. File uploads and multipart forms are unsupported. |
| Presentation | A validated display list paints into the VibeOS desktop. Desktop graphics acceleration depends on the selected VM and driver. | 1 MiB per display list. The page renderer uses CPU drawing. A worker failure can be recovered from with the classic reader. |

Each render rebuilds the page from its response and the available assets.
After scripts run, the worker computes styles and layout. Resource loads,
clicks, zoom and resizing can trigger another pass. Browser retains live
form edits separately. See the [worker notes](../ports/ladybird/README.md)
for the protocol, source boundaries and individual limits.

### Rebuild without disturbing saved data

The source checkout lives outside the kernel. Staging uses the chosen
build directory. Run `make -j8 ladybird-image` again after changes. For a
fresh build, use a separate directory such as
`make -j8 BUILD_DIR=build/ladybird-check ladybird-image`. The default
`make clean` removes the entire `build/` tree, including the checkout and
saved disks. Keep a separate backup of any guest data you need.

## Link resolution in the ELF64 worker

The [LibURL port](../ports/ladybird/url/) stages the upstream URL state
machine, serialization, host, input, scheme, percent encoding and types
modules, plus AK's integer parser. It links Rust `core` and `alloc` with
the guest allocator. The build omits C++ blob handles, origin APIs,
form serialization, ICU IDNA processing and non-UTF-8 codecs. Query
encoding uses LibURL's UTF-8 path. Domain normalization rejects non-ASCII
hosts after percent decoding.

Interactive HTML links use the page address and the document's base URL.
Only HTTP(S) targets with ASCII hostnames or IPv4 addresses are eligible.
The reader rejects credentials, port zero, unsupported schemes, IPv6,
control characters, empty links and addresses longer than 511 bytes.
The same byte limit applies to the resolved target. The application then
checks Ladybird's LibHTTP restricted-port list. Classic-reader links,
redirects and address-bar entries still use the VibeOS network code.

## Optional 32-bit named references

`ladybird-image` enables `LADYBIRD_ENTITIES=1`, which adds Ladybird's named
character reference matcher to the classic reader, including the 32-bit
fallback. To build only the ELF64 component alongside the ordinary reader,
use `make WITH_LADYBIRD=1 image`. The matcher needs Clang, binutils and
Rust's `i686-unknown-linux-gnu` or `wasm32-unknown-unknown` core library.
The build runs LibWeb's own table generator, compiles its unmodified
`entities.rs` with the [VibeOS binding](../kernel/net/ladybird.rs), then
lowers the 32-bit little-endian LLVM IR to a freestanding i386 object.
The tested toolchain used Rust 1.101.0 with the wasm32 core library and
Clang 23.1.5. This path uses no Wasm runtime. It is specific to this
integer-only module and requires compatible Rust and Clang LLVM versions.
Bounds checks remain active. An invalid generated table traps, and the build
rejects unexpected Rust runtime dependencies.

The matcher supports both Unicode scalars of a named reference and handles
semicolon-less names differently in attributes and text. GET values preserve
UTF-8. The classic reader folds common punctuation for the ASCII font and
shows a question mark for unavailable glyphs. Its numeric reference handling
remains limited. The ELF64 LibWeb tokenizer handles its own references.

## Verification

Run the guest tests on disposable QEMU snapshots. They use local fixtures.

| Command | Coverage |
| --- | --- |
| `make test-lady` | Guest ELF headers, HTML, CSS, fonts, layout, JavaScript evaluation and click replay through host harnesses. |
| `make test-libjs` | LibJS parser against Ladybird AST fixtures plus syntax and size checks. |
| `make test-lady-guest` | Command-line reader, including local VibeFS files and script suppression. |
| `make test-libweb` | Host checks, LibURL and LibJS fixtures, network navigation, multi-read pages and reference tables. |
| `make test-libweb-dual` | Independent cancellation at 512 MiB and the shared execution slot at 256 MiB. |
| `make test-browser-rich` | Compressed HTML and CSS, image pixels, script changes, event replay, zoom, links, cookies, GET and POST, and blocked cross-origin resources. |

To exercise the single-slot or VirGL presentation paths explicitly, build
`ladybird-image` and run the commands below. The VirGL check needs a
working render node. The test records screenshots, serial output and HTTP
requests in the selected directories.

```sh
python3 scripts/test-browser-rich.py build/accelerated/vibeos.img --memory 256 --output build/accelerated/rich-256
python3 scripts/test-browser-rich.py build/accelerated/vibeos.img --virgl --output build/accelerated/rich-gl
```

On the pinned source, the LibJS host check matched 288 top-level statement
kinds across 97 upstream AST fixtures and checked four unsupported scripts.
The guest resource and interaction checks passed on KVM with 256 and
512 MiB, and on the VirGL path.

### Earlier parser and reference checks

The following commands reproduce the individual checks in another build
directory.

```sh
make -j8 BUILD_DIR=build/ladybird-check WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1 image
make BUILD_DIR=build/ladybird-check test-liburl test-lady
python3 scripts/test-ladybird-entities.py build/ladybird-check --liburl
```

The LibURL host check exercised the same Rust library used by the guest
against 130 applicable cases from Ladybird's imported Web Platform Tests
and 24 VibeOS cases. The ELF32 check covered all 2,231 names in
`Entities.json` across 4,467 cases. Both tests run locally.

The QEMU test used disposable disk snapshots and a local HTTP server.
It checked text copied through the clipboard, an attribute containing a
two-scalar reference submitted in a GET form, and a link parsed by
`/bin/lady`. With a relative HTML base and an encoded parent path, the
server received `/docs/A%20B?x=1&y=%C2%A9`. The two additional links
using a restricted port and a file URL stayed inactive. The serial logs
and screenshots are in the selected build directory under `entities-test/`.

## Full upstream build attempt

```sh
scripts/ladybird-build.sh host
```

This is a separate host build using CMake, Ninja and installed libraries
with network downloads disabled. CMake 4.5.1 and Clang 23.1.5 configured the
compilers here, then `Meta/CMake/check_for_dependencies.cmake` stopped at
`find_package(FastFloat CONFIG REQUIRED)`. The development headers for
LLVM libc and the C++ zmij package were also unavailable. Local pkg-config
lookups for ANGLE, Skia and the three Ladybird FFmpeg packages failed.
An offline Cargo build of the upstream HTML tokenizer workspace stopped
while resolving `cbindgen`. No dependencies were bootstrapped.

An eventual full guest build would also need a VibeOS platform layer for
the C++ and Rust runtimes, application windows, fonts, shared memory,
threads, sockets, events, IPC and concurrently running helper processes.
Upstream selects the platform backends in `Libraries/LibCore/CMakeLists.txt`
and lists services such as WebContent, RequestServer and Compositor in
`Meta/CMake/ladybird_helper_processes.cmake`. A host binary cannot be
installed as a VibeOS ELF64 program.
