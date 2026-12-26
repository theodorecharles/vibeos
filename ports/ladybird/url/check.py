"""Exercise the actual guest LibURL rlib against Ladybird's imported WPT fixtures."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


def cases(source):
    tests = source / "Tests/LibWeb/Text/input/wpt-import/url/resources/urltestdata.json"
    for case in json.loads(tests.read_text()):
        if not isinstance(case, dict) or not case.get("base"):
            continue
        # This API resolves interactive links against an existing web page.
        # Only include cases with bases and targets this network stack accepts.
        base, link = case["base"], case["input"]
        if not re.match(r"^https?://[A-Za-z0-9.-]+/", base):
            continue
        if not link or not link.isascii() or any(ord(c) < 32 or ord(c) == 127 for c in link):
            continue
        if case.get("failure"):
            yield base, link, None
        elif (case["protocol"] in ("http:", "https:") and not case["username"] and not case["password"]
              and case["port"] != "0" and re.fullmatch(r"[A-Za-z0-9.-]+", case["hostname"])
              and len(case["href"]) <= 511):
            yield base, link, case["href"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("library", type=Path)
    args = parser.parse_args()
    checks = list(cases(args.source))
    count = len(checks)
    if count < 100:
        raise RuntimeError("Unexpectedly small WPT fixture set")
    base = "https://EXAMPLE.org:443/a/b/c?key=1"
    checks += [
        ("about:vibeos", "https://example.org", "https://example.org/"),
        ("file:///Docs/test.html", "http://EXAMPLE.org", "http://example.org/"),
        ("file:///Docs/test.html", "../private.html", None),
        ("file:///Docs/test.html", "file:///etc/private.html", None),
        (base, "../a b?q=café#here", "https://example.org/a/a%20b?q=caf%C3%A9#here"),
        (base, "%2e%2e/é", "https://example.org/a/%C3%A9"),
        (base, "//0x7f.1:8888/ok", "https://127.0.0.1:8888/ok"),
        (base, "//%65xample.ORG:443", "https://example.org/"),
        (base, "?", "https://example.org/a/b/c?"),
        (base, "#part", "https://example.org/a/b/c?key=1#part"),
    ]
    checks.extend((base, link, None) for link in [
        "mailto:user@example.org", "file:///home/user", "javascript:1", "//user:pass@test/",
        "//höst/", "//%c3%a9/", "//[::1]/", "//test:0/", "//test:65536/", "//a_b.com/",
        "https://bad\nhost/", "", "a" * 512, "é" * 100,
    ])

    def quoted(s):
        # Generate only escaped input. Checks use the same rlib that links into /bin/lady.
        return '"' + ''.join(f"\\u{{{ord(c):x}}}" for c in s) + '"'

    rows = []
    for base, link, target in checks:
        expected = "None" if target is None else f"Some({quoted(target)})"
        rows.append(f"({quoted(base)}, {quoted(link)}, {expected}),")
    code = """
        fn main() {
            for (base, input, expected) in [
    """ + "\n".join(rows) + """
            ] {
                assert_eq!(vibe_url::resolve(base, input).as_deref(), expected, "{base:?} {input:?}");
            }
        }
    """
    with tempfile.TemporaryDirectory(prefix="vibe-url-") as tmp:
        test = Path(tmp) / "check"
        subprocess.run(["rustc", "--edition=2024", "-Cpanic=abort", "-Crelocation-model=static",
                        "--extern", f"vibe_url={args.library}", "-", "-o", test],
                       input=code, text=True, check=True)
        subprocess.run([test], check=True)
    print(f"PASS LibURL resolved {count} applicable WPT cases and {len(checks) - count} VibeOS cases")


if __name__ == "__main__":
    main()
