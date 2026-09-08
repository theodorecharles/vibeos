#!/bin/sh
set -eu

vmx=$1

cat > "$vmx" <<'EOF'
.encoding = "UTF-8"
config.version = "8"
virtualHW.version = "16"
displayName = "VibeOS"
guestOS = "other"
memsize = "128"
floppy0.present = "FALSE"
ethernet0.present = "FALSE"
usb.present = "FALSE"
sound.present = "FALSE"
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
