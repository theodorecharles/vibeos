#!/usr/bin/env python3
"""Compile docs/help/*.md to VibeOS Help's read-only AppFS volume entry.

VHB1 is little-endian. The header is followed by fixed-size blocks, inline
spans, and a NUL-terminated string per block. Both code and links decorate
the same text that the guest searches, wraps, and copies to its clipboard.
"""
import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import struct
import tempfile

HEADER = struct.Struct("<4sHHHH")  # magic, blocks, chapters, spans, reserved
BLOCK = struct.Struct("<BBHHH")    # kind, chapter, text bytes, first span, span count
SPAN = struct.Struct("<HHH")       # start, end (exclusive), target or special style
TITLE, SECTION, HEADING, BODY, LIST, CODE, TIP = range(7)
BOLD, INLINE = 65534, 65535
INLINE_PATTERN = re.compile(r"`([^`]+)`|\*\*([^*]+)\*\*|\[([^\]]+)\]\(([^)]+)\)")
ASCII = str.maketrans({"’": "'", "‘": "'", "“": '"', "”": '"', "—": " - ",
                       "–": "-", "…": "...", "→": "->", "←": "<-", "\xa0": " "})


@dataclass
class Block:
    kind: int
    chapter: int
    text: str
    spans: list


def inline(text):
    spans = []
    last = 0
    body = ""
    for m in INLINE_PATTERN.finditer(text):
        body += text[last:m.start()]
        start = len(body)
        if m[1]:
            content, target = m[1], INLINE
        elif m[2]:
            content, target = m[2], BOLD
        else:
            content, target = m[3].replace("`", ""), m[4]
        if not content.strip():
            raise ValueError(f"Empty Help span in {text!r}")
        body += content
        spans.append((start, len(body), target))
        last = m.end()
    return body + text[last:], spans


def parse(path, chapter):
    lines = path.read_text(encoding="utf8").translate(ASCII).expandtabs(4).splitlines()
    blocks = []
    pending = []
    kind = BODY
    fence = False

    def add(kind, source):
        text, spans = (source, []) if kind == CODE else inline(source)
        if not text.isascii() or any(ord(c) < 32 or ord(c) > 126 for c in text):
            raise ValueError(f"{path}: unsupported glyph in {source!r}")
        if len(text) > 4096:
            raise ValueError(f"{path}: split the paragraph starting {text[:60]!r}")
        if (not text.strip() and kind != CODE) or ((kind == TITLE) != (not blocks)):
            raise ValueError(f"{path}: expected one leading # Title and nonempty text")
        blocks.append(Block(kind, chapter, text, spans))

    def flush():
        if pending:
            add(kind, " ".join(pending))
            pending.clear()

    for raw in lines:
        line = raw.strip()
        header = re.fullmatch(r"(#{1,3})\s+(.+)", line)
        if line.startswith("```"):
            flush()
            fence = not fence
        elif fence:
            add(CODE, raw)
        elif not line:
            flush()
        elif header:
            flush()
            add(len(header[1]) - 1, header[2])
        elif re.match(r"^([-*+] |\d+\. |\> )", line):
            flush()
            kind = TIP if line.startswith(">") else LIST
            pending.append(line[2:] if kind == TIP else line)
        else:
            if not pending:
                kind = BODY
            pending.append(line)
    if fence or not (blocks or pending):
        raise ValueError(f"{path}: empty file or unterminated code block")
    flush()
    if sum(len(b.text) + 1 for b in blocks) > 65536:
        raise ValueError(f"{path}: split this chapter to fit the desktop clipboard")
    return blocks


def compile_book(directory):
    paths = sorted(directory.glob("*.md"))
    if not 1 <= len(paths) <= 64:
        raise ValueError("Expected between one and 64 chapters")
    blocks, targets = [], {}
    for chapter, path in enumerate(paths):
        targets[path.name] = len(blocks)
        for b in parse(path, chapter):
            if b.kind <= HEADING:
                slug = re.sub(r"[^a-z0-9_ -]", "", b.text.lower()).replace(" ", "-")
                base = f"{path.name}#{slug}"
                anchor, suffix = base, 1
                while anchor in targets:
                    anchor = f"{base}-{suffix}"
                    suffix += 1
                targets[anchor] = len(blocks)
            blocks.append(b)
    count = sum(len(b.spans) for b in blocks)
    if len(blocks) > 8192 or count > 16384:
        raise ValueError("Help index exceeds 8192 blocks or 16384 spans")
    book = bytearray(HEADER.pack(b"VHB1", len(blocks), len(paths), count, 0))
    spans = bytearray()
    for b in blocks:
        book.extend(BLOCK.pack(b.kind, b.chapter, len(b.text), len(spans) // SPAN.size, len(b.spans)))
        for start, end, target in b.spans:
            if isinstance(target, str):
                name = paths[b.chapter].name
                if target.startswith("#"):
                    target = name + target
                target = target.removeprefix("./")
                if target not in targets:
                    raise ValueError(f"{name}: missing Help link target {target!r}")
                target = targets[target]
            spans.extend(SPAN.pack(start, end, target))
    book.extend(spans)
    for b in blocks:
        book.extend(b.text.encode("ascii") + b"\0")
    if len(book) > 256 * 1024:
        raise ValueError("Compiled Help exceeds 256 KiB")
    return book


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        book = compile_book(args.directory)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as tmp:
        tmp.write(book)
    Path(tmp.name).replace(args.output)
    _, blocks, chapters, spans, _ = HEADER.unpack_from(book)
    print(f"Help: {chapters} chapters, {blocks} blocks, {spans} spans, {len(book)} bytes")


if __name__ == "__main__":
    main()
