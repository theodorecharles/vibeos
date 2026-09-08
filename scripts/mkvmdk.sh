#!/bin/sh
set -eu

image=$1
vmdk=$2
bytes=$(stat -c%s "$image")
sectors=$(( bytes / 512 ))
cylinders=$(( sectors / 63 / 16 ))

cat > "$vmdk" <<EOF
# Disk DescriptorFile
version=1
CID=56494245
parentCID=ffffffff
createType="monolithicFlat"

# Extent description
RW $sectors FLAT "$(basename "$image")" 0

# The Disk Data Base
ddb.adapterType = "ide"
ddb.geometry.cylinders = "$cylinders"
ddb.geometry.heads = "16"
ddb.geometry.sectors = "63"
ddb.virtualHWVersion = "4"
EOF
