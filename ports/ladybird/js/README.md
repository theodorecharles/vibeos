# LibJS parser in the VibeOS worker

Run `make ladybird-source` to prepare the pinned source tree, then
`make test-libjs`. The test links the same Rust library as the worker.
It checks the order and kinds of top-level statements against Ladybird's
AST fixtures, plus retained function bodies, literal decoding, syntax
errors and input limits.

`js.mk` stages the upstream Rust parser and AK zone and hash modules
under the build directory. It imports `Vec` from `alloc` for the AK zone,
backs the zone with the worker allocator, and adds the bridge to the
parser crate. The host needs a C compiler, ICU headers and `libicuuc`.
The build records the host ICU version's Unicode identifier ranges in
Rust tables so the guest has no dependency on an ICU runtime.

`vibe_js::parse` accepts a classic script of up to 32 KiB of UTF-8.
It reserves an 8 MiB zone and passes a 384 KiB stack budget to LibJS.
The callback borrows the UTF-16 source, interned names and complete
syntax tree, including nested functions. The zone is released when
the callback returns. Parse errors, module declarations and regular
expression literals skip the callback.

Execution uses the [VibeOS interpreter](../scripting.rs). A script
that parses successfully may still use features outside the interpreter's
subset. This build does not link Ladybird's bytecode compiler or VM.
