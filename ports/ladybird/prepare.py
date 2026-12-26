"""Stage a no_std build of Ladybird's HTML parser. Never edit the source tree."""

from pathlib import Path
import argparse
import os
import subprocess


def change(source, old, new):
    if source.count(old) != 1:
        raise SystemExit(f"Ladybird port needs updating for this revision near {old!r}")
    return source.replace(old, new)


def stage(root, out):
    out.mkdir(parents=True, exist_ok=True)
    html = root / "Libraries/LibWeb/HTML/Parser/Rust"
    ak = root / "AK/Rust/src"
    css = root / "Libraries/LibWeb/CSS/Syntax/Rust/src"

    # Use Ladybird's own table generator. It builds with rustc alone.
    generator = out / "generate-tables"
    subprocess.run(["rustc", "--edition=2024", html / "build.rs", "-o", generator], check=True)
    subprocess.run([generator], check=True, stdout=subprocess.DEVNULL, env={
        **os.environ, "OUT_DIR": str(out), "CARGO_MANIFEST_DIR": str(html),
    })

    # The standalone name representation in upstream's Rust tests stores tag
    # names by value instead of interning them in the browser's C++ process.
    def standalone(text):
        return text.replace("#[cfg(test)]", "#[cfg(vibeos)]").replace(
            "#[cfg(not(test))]", "#[cfg(not(vibeos))]")

    names = out / "known_names_generated.rs"
    names.write_text(standalone(names.read_text()))

    for module in ("tokenizer", "scan", "token", "parser", "entities", "known_names", "code_units",
                   "character_types", "unicode_utils", "utf16_view", "block", "lexer"):
        folder = ak if module in {"character_types", "unicode_utils", "utf16_view"} else html / "src"
        if module in {"block", "lexer"}:
            folder = css
        source = (folder / (module + ".rs")).read_text()
        if module == "lexer":
            # Vec already implements the CSS lexer's UnitSink. Avoid bringing
            # the external smallvec crate into the guest for three code units.
            source = change(source, "smallvec::SmallVec::<[u16; 3]>::new()", "Vec::<u16>::new()")
            left = source.index("impl<const N: usize> UnitSink for smallvec::")
            right = source.index("/// Appends what", left)
            source = source[:left] + source[right:]
        if module == "token":
            boundary = "#[cfg(test)]\nmod spare_buffer_tests"
            if boundary not in source:
                raise SystemExit("Unrecognized standalone name implementation")
            prefix, suffix = source.split(boundary)
            source = standalone(prefix) + boundary + suffix
        if module == "parser":
            # Use alloc's ordered map instead of std's randomly seeded HashMap.
            source = change(source, "Debug, Eq, Hash, PartialEq)]\n#[repr(transparent)]\npub struct TreeNode",
                            "Debug, Eq, Hash, PartialEq, Ord, PartialOrd)]\n#[repr(transparent)]\npub struct TreeNode")
        if module == "utf16_view":
            # Omit only conversions to/from the C++ owning UTF16 strings.
            source = change(source, "use crate::{Utf16String, Utf16StringUnits};", "")
            left = source.index("impl<'a> From<Utf16StringUnits")
            right = source.index("impl<'a> Utf16View<'a> {", left)
            source = source[:left] + source[right:]
        # Rust's no_std prelude omits Vec, String, Box and the conversion traits.
        # Appending this import keeps upstream inner documentation intact.
        (out / (module + ".rs")).write_text(source + "\n#[allow(unused_imports)] use crate::prelude::*;\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    stage(args.source.resolve(), args.output.resolve())
