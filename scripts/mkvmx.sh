#!/bin/sh
set -eu

vmx=$1

# Preserve Workstation's identity, device addresses and user display choices.
# Existing legacy machines receive the devices introduced by the desktop update.
template=$(mktemp "${vmx}.XXXXXX")
trap 'rm -f "$template"' EXIT
cat > "$template" <<'EOF'
.encoding = "UTF-8"
config.version = "8"
virtualHW.version = "16"
displayName = "VibeOS"
guestOS = "other-64"
firmware = "bios"
memsize = "512"
rtc.diffFromUTC = "0"
floppy0.present = "FALSE"
ethernet0.present = "TRUE"
ethernet0.virtualDev = "e1000"
ethernet0.connectionType = "nat"
ethernet0.startConnected = "TRUE"
usb.present = "FALSE"
sound.present = "TRUE"
sound.virtualDev = "hdaudio"
sound.autodetect = "TRUE"
sound.startConnected = "TRUE"
vmmouse.present = "TRUE"
serial0.present = "TRUE"
serial0.fileType = "file"
serial0.fileName = "vibeos-serial.log"
svga.autodetect = "TRUE"
svga.maxWidth = "1920"
svga.maxHeight = "1080"
svga.vramSize = "16777216"
ide0:0.present = "TRUE"
ide0:0.fileName = "vibeos.vmdk"
ide0:0.deviceType = "disk"
bios.bootOrder = "hdd"
checkpoint.vmState = ""
EOF

python3 - "$template" "$vmx" <<'PYVMX'
from pathlib import Path
import sys

template, output = map(Path, sys.argv[1:])
required = template.read_text().splitlines()
if output.exists():
    lines = output.read_text().splitlines()
    def key(line):
        return line.partition('=')[0].strip().lower()
    positions = {key(line): i for i, line in enumerate(lines) if '=' in line}
    legacy = 'ethernet0.virtualdev' not in positions and 'sound.virtualdev' not in positions
    for line in required:
        name = key(line)
        if name not in positions:
            lines.append(line)
        elif legacy and name in ('ethernet0.present', 'sound.present'):
            lines[positions[name]] = line
    template.write_text('\n'.join(lines) + '\n')
    template.chmod(output.stat().st_mode & 0o777)
template.replace(output)
PYVMX
