"""Regression checks against the guest LibWeb/LibURL archives and ELF layout."""
from pathlib import Path
import struct
import subprocess
import sys


def main():
    runner, app = map(Path, sys.argv[1:])
    binary = app.read_bytes()
    assert binary[:7] == b"\x7fELF\x02\x01\x01"
    assert struct.unpack_from("<HH", binary, 16) == (2, 62)  # ET_EXEC, AMD64
    phoff = struct.unpack_from("<Q", binary, 32)[0]
    stride, count = struct.unpack_from("<HH", binary, 54)
    headers = [struct.unpack_from("<II", binary, phoff + stride * n) for n in range(count)]
    assert headers == [(1, 5), (1, 6)]  # RX and RW, no interpreter or dynamic loader

    def parse(text, address="https://example.org/new/page", result=0):
        if isinstance(text, str):
            text = text.encode()
        p = subprocess.run([runner, address], input=text, capture_output=True, timeout=4)
        assert p.returncode == result, (text[:160], p.returncode, p.stderr)
        return p.stdout.decode("utf-8")

    assert parse("<meta charset=utf-8><title>Sky</title><script>bad()</script>"
                 "<style>foo</style><p>text1<br>text2<p>ok") == "Sky\ntext1\ntext2\nok\n"
    # The tree builder moves misplaced text *before* the table (foster parenting).
    assert parse("<table><tr><td>one<td>two</tr>misplaced</table>") == "misplaced\none two\n"
    assert parse("<p>Text <span hidden>hidden</span> <img alt='visible'><pre> a  b\n  c</pre>") == (
        "Text visible\n a  b\n  c\n"
    )
    assert parse("<template>absent</template><noscript>news</noscript><ul><li>A<li>B</ul>") == (
        "news\n* A\n* B\n"
    )
    assert parse("<svg><script>absent</script><text>value</text></svg>") == "value\n"
    assert parse("<p>☃ &NotEqualTilde; &#x1f600; &copy;") == "☃ ≂̸ 😀 ©\n"
    assert parse(b"\xef\xbb\xbf<p>bad \xff byte") == "bad \ufffd byte\n"
    assert parse('<p>See <a href="../x?q=1&amp;y=2">details</a>.') == (
        "See \x01https://example.org/x?q=1&y=2\x02details\x03.\n"
    )
    assert parse('<base href="../base/"><a href="story">here</a>') == (
        "\x01https://example.org/base/story\x02here\x03\n"
    )
    assert parse('<a href="story">here</a>', "") == "here\n"
    assert parse('<p>\x01\x02\x03<a href="/&#x01;foo">x&#x02;</a>z') == "xz\n"
    for url in ("javascript:boom()", "data:text/plain,test", "http://example.org:6667",
                "http://user:pass@example.org/", "https://invalid:99999", "/" + "a" * 512):
        assert parse(f'<a href="{url}">label</a>') == "label\n"
    assert parse("<!--" + "x" * 100000 + "--><h1>large</h1>") == "\x04large\x05\n"
    assert parse("<h1>\x04Heading&#x05;</h1>Body<h2>Next</h2>") == "\x04Heading\x05\nBody\n\x04Next\x05\n"
    assert parse("<h2>Plain</h2>", "") == "Plain\n"
    assert parse("<h3><a href='/link'>Header</a></h3>") == (
        "\x04\x01https://example.org/link\x02Header\x03\x05\n"
    )
    assert parse('<p style="display:none !important;display:block">hidden</p>visible') == "visible\n"
    assert parse(r'<span style="Display: /* a */ n\6f ne">hidden</span>visible') == "visible\n"
    assert parse('<div style="visibility:hidden">no<span style="visibility:visible">ok</span></div>') == "ok\n"
    assert parse('<div style="text-transform:uppercase">one <i style="text-transform:lowercase">'
                 'tWo</i> three</div>') == "ONE two THREE\n"
    assert parse('<div style="white-space:pre"> a   b\n  c </div>') == " a   b\n  c \n"
    assert parse('a<span style="display:block">b</span>c<span style="display:inline">d</span>') == "a\nb\ncd\n"
    assert parse('<div style="--x:fn(foo;display:none;bar);white-space: normal">a   b</div>') == "a b\n"

    assert parse('<style>span{display:none} .ok{display:inline} #big{text-transform:uppercase}</style>'
                 '<span>hidden</span><span id=big class="a ok">shown</span>') == "SHOWN\n"
    assert parse('<p class=gone>before</p><style>.gone{display:none}</style>after') == "after\n"
    assert parse('<style>.gone{display:none!important} #ok{display:block}</style>'
                 '<p class=gone id=ok style="display:inline">old</p>after') == "after\n"
    assert parse('<template><style>p{display:none}</style><base href="/wrong/"></template>'
                 '<p><a href="right">ok</a>') == "\x01https://example.org/new/right\x02ok\x03\n"
    assert parse('<style>h1,p{display:none}</style><p>hidden</p>after') == "after\n"
    assert parse('<style>.hi{text-transform:uppercase}.bye{text-transform:lowercase}</style>'
                 '<p class="bye hi">How are you?</p>') == "how are you?\n"
    assert parse("x" * 131072, result=1) == ""
    assert parse("") == ""
    print(f"PASS static VibeOS ELF64 ({len(binary)} bytes), LibWeb HTML and CSS, UTF-8, link framing and LibURL")


if __name__ == "__main__":
    main()
