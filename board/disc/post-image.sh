#!/bin/sh
set -e
IMG="$BINARIES_DIR/rootfs.squashfs"
SIZE=100663296

used=$(stat -c %s "$IMG")
[ "$used" -le "$SIZE" ] || { echo "rootfs.squashfs is $used bytes, max $SIZE"; exit 1; }
cd "$BINARIES_DIR"
sha256sum rootfs.squashfs > sha256sums.txt
echo "post-image: rootfs.squashfs $used bytes"
