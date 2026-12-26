"""Exercise the isolated HTML worker's display protocol through its host runner."""

from collections import namedtuple
from pathlib import Path
import struct
import subprocess
import sys

Record = namedtuple("Record", "kind flags font radius x y w h fg bg link id action data")
HEADER = struct.Struct("<BBBBiiiiIIHHII")
RECT, TEXT, IMAGE, FIELD, LINK, END, RESOURCE = range(1, 8)


def render(runner, source, width=640, zoom=1):
    out = subprocess.check_output(
        [runner, "https://example.org/news/article", str(width), str(zoom)],
        input=source.encode("utf-8"), timeout=8,
    )
    assert out[:4] == b"VBL1"
    offset = 8 + struct.unpack_from("<I", out, 4)[0]
    results = []
    links = set()
    while offset < len(out):
        *fields, n = HEADER.unpack_from(out, offset)
        offset += HEADER.size
        r = Record(*fields, out[offset:offset + n])
        offset += n
        assert len(r.data) == n and RECT <= r.kind <= RESOURCE
        assert 0 <= r.h <= 1_000_000 and 0 <= r.w <= width
        assert 0 <= r.x <= width and 0 <= r.y <= 1_000_000
        if r.kind == TEXT:
            assert 8 <= r.font <= 64 and r.w and r.h and r.data
            assert not any(ord(c) < 32 for c in r.data.decode("utf-8"))
        if r.kind == LINK:
            assert r.link not in links and 1 <= r.link <= 128
            links.add(r.link)
        elif r.link:
            assert r.link in links
        results.append(r)
    assert offset == len(out) and results[-1].kind == END
    assert sum(r.kind == END for r in results) == 1
    assert len(results) <= 14_000
    return results


def copied(records):
    return "".join(
        ("\n" if r.flags & 32 else " " if r.flags & 16 else "") + r.data.decode()
        for r in records if r.kind == TEXT
    )


def main():
    runner = Path(sys.argv[1])
    page = ('<head><title>Only in title bar</title><style>'
            'body{background:#eef4fa}.box{width:300px;margin:0 auto;background:#fff;'
            'padding:10px;border:2px solid #336699;border-radius:8px;text-align:center}'
            '</style></head><div class=box><h1>Heading</h1><p>Read <a href="../guide">'
            'the guide</a> and <i>more</i>.</p></div>')
    rows = render(runner, page)
    assert rows[0].bg == 0xEEF4FA
    box = next(r for r in rows if r.kind == RECT and r.fg == 0x336699)
    assert (box.x, box.w, box.radius, box.id) == (158, 324, 8, 2)
    title = next(r for r in rows if r.data == b"Heading")
    assert title.flags & 1 and title.font > 20 and abs(2 * title.x + title.w - 640) <= 1
    assert next(r for r in rows if r.kind == LINK).data == b"https://example.org/guide"
    assert next(r for r in rows if r.data == b"the guide").link == 1
    assert next(r for r in rows if r.data == b"more").flags & 2
    assert copied(rows) == "Heading\nRead the guide and more."
    anchors = render(runner, '<a href="/empty"></a><a href="/hidden"><span hidden>Ignored</span>'
                     '</a><a href="/gone"><span style="visibility:hidden">No</span></a>'
                     '<a href="/ok" style="visibility:hidden">'
                     '<em style="visibility:visible">Yes</em></a>')
    assert [r.data for r in anchors if r.kind == LINK] == [b"https://example.org/ok"]
    assert copied(anchors) == "Yes" and next(r.link for r in anchors if r.kind == TEXT) == 1

    flex = ('<div style="display:flex;gap:12px"><section style="background:#abc">'
            'Left</section><section style="background:#def">Right<br>Second</section></div>')
    for width in (175, 640):
        rows = render(runner, flex, width)
        a, b = (r for r in rows if r.kind == RECT and r.bg in (0xAABBCC, 0xDDEEFF))
        if width == 640:
            assert a.x + a.w + 12 == b.x and a.y == b.y and a.h == b.h
        else:
            assert a.x == b.x and a.y + a.h + 12 == b.y
    table = render(runner, "<table><tr><th>City<th>Time<tr><td>Oslo<td>Now</table>")
    a, b, c, d = (r for r in table if r.kind == TEXT)
    assert a.y == b.y < c.y == d.y and a.x < b.x and c.x < d.x
    assert copied(render(runner, "<ol><li>First<li>Second</ol>")) == "1. First\n2. Second"
    pre = render(runner, "<pre>  A\nB</pre>")
    assert copied(pre) == "  A\nB" and all(r.flags & 8 for r in pre if r.kind == TEXT)

    phrase = "Café on 123 Main St. " * 12 + "é" * 70
    page = f"<a href='/n'>{phrase}</a>"
    counts = []
    for zoom in (1, 2):
        rows = render(runner, page, 260, zoom)
        text = [r for r in rows if r.kind == TEXT]
        assert copied(rows) == phrase
        assert all(r.link == 1 and r.x + r.w <= 260 for r in text)
        assert all(a.y + a.h <= b.y for a, b in zip(text, text[1:]))
        counts.append(len(text))
    assert counts[1] > counts[0]

    controls = render(runner, '<form><input type=hidden name=token value=a></form>'
                      '<button type=button onclick="this.textContent=1">One</button>'
                      '<img src="/img.png" width=48 height=32 alt="Image">')
    hidden, button = (r for r in controls if r.kind == FIELD)
    assert (hidden.id, hidden.w, hidden.h) == (0, 0, 0) and hidden.data[1] & 64
    assert button.id == 1 and button.action and button.w and button.h
    picture = next(r for r in controls if r.kind == IMAGE)
    assert (picture.id, picture.w, picture.h, picture.data) == (0, 48, 32, b"Image")
    controls = render(runner, '<form style="display:flex"><input name=x>'
                      '<input type=hidden name=y><div hidden>Skip<select name=z>'
                      '<option>Hidden</option></select></div><input name=w></form>')
    first, hidden, select, last = (r for r in controls if r.kind == FIELD)
    assert (first.id, hidden.id, select.id, last.id) == (0, 1, 2, 3)
    assert all(r.w == r.h == 0 and r.data[1] & 64 for r in (hidden, select))
    assert not copied(controls) and first.x == 12 and last.x == 320

    # Ensure bounded depth and list capacity still yield a complete stream.
    rows = render(runner, "<div>" * 500 + "deep" + "</div>" * 500 + "<p>End")
    assert copied(rows).endswith("End")
    rows = render(runner, "<b>b</b>i" * 14000, width=160)
    assert len(rows) > 1000
    # Uppercasing this Greek character expands one scalar into three. The
    # clipboard has a separate byte budget, independent of the display list.
    rows = render(runner, '<p style="text-transform:uppercase">' + "ΐ" * 30000)
    assert 130_000 < len(copied(rows).encode()) <= 128 * 1024
    print("PASS LibWeb display records, alignment, wrapping, zoom, rows, lists, fields and bounds")


if __name__ == "__main__":
    main()
