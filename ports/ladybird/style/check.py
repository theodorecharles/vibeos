"""Exercise Ladybird CSS tokenization, the author cascade and resulting display commands."""

from pathlib import Path
import struct
import subprocess
import sys
from typing import NamedTuple


class Command(NamedTuple):
    kind: int
    flags: int
    font: int
    radius: int
    left: int
    top: int
    width: int
    height: int
    color: int
    background: int
    link: int
    border: int
    action: int
    text: str


def render(runner, html, width=500, zoom=1):
    record = struct.Struct("<BBBBiiiiIIHHII")
    data = subprocess.check_output(
        [runner, "https://example.org/", str(width), str(zoom)],
        input=html.encode(), timeout=4)
    assert data.startswith(b"VBL1")
    offset = 8 + int.from_bytes(data[4:8], "little")
    commands = []
    while offset < len(data):
        *fields, size = record.unpack_from(data, offset)
        offset += record.size
        assert size <= len(data) - offset
        commands.append(Command(*fields, data[offset:offset+size].decode()))
        offset += size
    assert commands[-1].kind == 6
    return commands


def main(runner):
    # Matching the nearest div alone would miss the valid path through its
    # ancestor. A '>' with a nonmatching immediate parent must fail.
    document = r"""
    <style>
    main p.tag { color: red!important }
    #answer { color: blue }
    main > div p.tag {
        color: rebeccapurple!important;
        font: bold italic 1.5rem/1.5 monospace;
        border: 2px solid rgb(20 40 60);
        text-align: center;
        padding: 4px 16px;
        border-radius: 10px;
        background: #deF;
        width: 160px;
        margin: 10px auto;
        text-decoration: underline
    }
    main > div > p, .hide { display: none }
    </style>
    <main><div><p>Hidden</p><section><div>
      <p id=answer class="tag other" style="color:black">Shown</p>
      <p class=hide>Hidden</p>
    </div></section></div></main>"""
    commands = render(runner, document)
    [run] = [c for c in commands if c.kind == 2]
    [panel] = [c for c in commands if c.kind == 1 and c.background == 0xddeeff]
    assert run.text == "Shown" and run.color == 0x663399
    assert run.font == 24 and run.flags & 15 == 15
    assert (panel.color, panel.border, panel.radius) == (0x14283c, 2, 10)
    assert (panel.width, panel.height) == (196, 48)
    assert 2 * panel.left + panel.width == 2 * run.left + run.width == 500

    commands = render(runner, r"""
      <style>
      .a { margin-left: 12px !important; margin: 2px; padding: 2px 0 2px 4px }
      .a.b { color: hsl(-120deg 100% 50%); color: #badhex; font-size: 12pt }
      .a { color: red; padding-left: 8px }
      .b { padding: 5px -1px; margin: 0; font-style: normal }
      .a:hover { color: red !important }
      .a > em { background-color: rgb(50%,0%,100%); font-size: 150%; color: r\65 d }
      </style>
      <body style="margin:0"><div class="b a">First <em>Second</em></div>""")
    first, second = [c for c in commands if c.kind == 2]
    assert first.text == "First" and first.left == 20
    assert (first.font, first.color, first.flags & 2) == (16, 0x0000ff, 0)
    assert (second.font, second.color, second.background) == (24, 0xff0000, 0x8000ff)
    commands = render(runner, """
      <style>
      p {
        color: rgb(10 20 var(--blue));
        background-color: var(--missing, var(--brand, red));
        font-size: 18px;
        font-size: var(--cycle);
        font-size: var(--n)px;
      }
      </style>
      <style>
      :root {
        --brand: rebeccapurple !important;
        --cycle: var(--cycle);
        --blue: 180;
        --n: 24;
      }
      :root { --brand: orange }
      </style>
      <p>Constants</p>""")
    [run] = [c for c in commands if c.kind == 2]
    assert (run.font, run.color) == (18, 0x0a14b4)
    assert any(c.kind == 1 and c.background == 0x663399 for c in commands)
    responsive = """
      <style>
      p { color: blue; }
      @media only screen and (min-width: 300px) and (max-width: 25em) {
        p { color: green }
      }
      @media print, (min-width: 500px) { p { color: red } }
      @media (min-width: 700px) { @media screen { p { color: rebeccapurple } } }
      </style>
      <p>Responsive</p>"""
    for width, zoom, expected in ((400, 1, 0x008000), (401, 1, 0x0000ff), (500, 1, 0xff0000),
                                  (700, 1, 0x663399), (700, 2, 0x008000)):
        [run] = [c for c in render(runner, responsive, width, zoom) if c.kind == 2]
        assert run.color == expected, (width, zoom, run)
    print("PASS LibWeb CSS media queries, selectors, precedence, typography, colors, box sizing and root variables")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
