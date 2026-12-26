"""Stage Ladybird's LibURL parser with UTF-8 queries, ASCII hosts and no C++ blob handles."""
from pathlib import Path
import argparse
import shutil


def substitute(text, left, right, replacement=""):
    """Match only the pinned revision, preserving the right delimiter."""
    if text.count(left) != 1:
        raise SystemExit(f"Unexpected LibURL revision near {left!r}")
    start = text.index(left)
    end = text.index(right, start + len(left))
    return text[:start] + replacement + text[end:]


def stage(source, output):
    dest = output / "url"
    dest.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(__file__).with_name("lib.rs"), output / "lib.rs")
    shutil.copyfile(source / "AK/Rust/src/string_conversions.rs", output / "string_conversions.rs")
    files = source / "Libraries/LibURL/Rust/src/url"
    for module in ("mod", "host", "input", "parser", "percent_encoding", "scheme", "serialize", "types"):
        name = module + ".rs"
        text = (files / name).read_text()
        if module == "mod":
            # The reader never owns blob URLs, HTML form serialization or origins.
            text = substitute(text, "mod blob_url_entry;", "mod host;",
                              "#[derive(Clone, Debug)] pub enum BlobUrlEntry {}\n")
            text = substitute(text, "use crate::origin::Host;", "pub(crate) use self::host")
            text = substitute(text, "pub fn parse_host<", "// https://url.spec.whatwg.org/#string-utf-8-percent-encode")
        elif module == "input":
            text = substitute(text, "impl<'a> From<ak::Utf16StringUnits", "impl<'a> From<&'a str>")
        elif module == "host":
            # Keep upstream ASCII normalization and IPv4 parsing. Reject hosts
            # that require ICU, including non-ASCII after percent decoding.
            text = substitute(text, "use libunicode_rust::idna", "use super::HostKind;")
            text = substitute(text, "    // 1. If beStrict is true:", "    let result = &output[result_start..];",
                              "    if be_strict || !domain.is_ascii() { return false; }\n"
                              "    domain.append_ascii_lowercase_to(output);\n")
            text = substitute(text, "        let mut decoder = encoding_rs::", "    } else {\n        input\n",
                              "        decoded = bytes;\n        UrlInput::Utf8(core::str::from_utf8(&decoded).ok()?)\n")
        elif module == "parser":
            text = substitute(text, "use encoding_rs::Encoding;", "use super::ExcludeFragment;")
            text = text.replace("use crate::textcodec::get_output_encoding;", "")
            text = text.replace("use super::percent_encoding::percent_encode_after_encoding_into;", "")
            text = substitute(text, "    // 5. Set encoding to", "    // 6. Let buffer",
                              "    if encoding.is_some() { return false; }\n")
            text = substitute(text, "                // 1. If encoding is not UTF-8", "                // OPTIMIZATION:")
            text = substitute(text, "                percent_encode_after_encoding_into(", "                    query_input,",
                              "                percent_encode_input_into(\n")
        elif module == "percent_encoding":
            text = substitute(text, "use encoding_rs::Encoding;", "#[allow(dead_code)]")
            text = substitute(text, "// https://url.spec.whatwg.org/#string-percent-encode-after-encoding",
                              "pub(super) fn append_percent_encoded_if_necessary")
        text += "\nuse alloc::{borrow::ToOwned, format, string::String, vec::Vec};\n"
        (dest / name).write_text(text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    stage(args.source, args.output)
