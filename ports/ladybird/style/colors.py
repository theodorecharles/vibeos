"""Stage Ladybird LibGfx's named CSS color table for use in the freestanding worker."""
from pathlib import Path
import re
import sys

root, dest = map(Path, sys.argv[1:])
source = (root / "Libraries/LibGfx/Color.cpp").read_text()
colors = re.findall(r'WebColor \{ (0x[0-9a-fA-F]{6}), "([a-z]+)"sv \}', source)
if len(colors) != 148 or len({name for _, name in colors}) != len(colors):
    raise SystemExit("Unexpected named color table in LibGfx/Color.cpp")
rows = ''.join(f'    ("{name}", {rgb}),\n' for rgb, name in sorted(colors, key=lambda row: row[1]))
dest.write_text(source[:source.index('*/') + 2] + '\n&[\n' + rows + ']\n')
