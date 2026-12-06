#!/bin/sh
# The gen_init_cpio list of the kernel's built-in initramfs, on stdout: busybox and libc from TARGET_DIR, init.sh as
# /init, and the Cypress radio firmware at /lib/firmware/brcm (the built-in drivers load it before the switch to the
# rootfs). FiiO's nvram and Bluetooth patch there are links into /fiio: left out, S35radio probes again later.
# --dev (disc-ml: the rootfs on the player is older than this tree): /ml carries the rootfs overlay and the binaries
# that changed since; init.sh puts it over the rootfs.
#
# Usage: mkinitramfs.sh [--dev] BUILD_DIR TARGET_DIR
set -e
DEV=
[ "$1" = --dev ] && { DEV=1; shift; }
HERE=$(cd "$(dirname "$0")" && pwd)
B=$(mkdir -p "$1" && cd "$1" && pwd)
T=$(cd "$2" && pwd)

S=$B/ml
rm -rf "$S"
mkdir -p "$S"
if [ -n "$DEV" ]; then
	cp -a "$HERE/rootfs-overlay/." "$S/"
	for f in bin/busybox usr/sbin/discd usr/bin/discui; do
		mkdir -p "$S/${f%/*}"
		cp "$T/$f" "$S/$f"
	done
fi

sed -e "s#@TARGET@#$T#g" -e "s#@HERE@#$HERE/initramfs#g" "$HERE/initramfs/initramfs.list"
echo "dir /lib/firmware 755 0 0"
echo "dir /lib/firmware/brcm 755 0 0"
for f in "$T"/lib/firmware/brcm/*; do [ -L "$f" ] || echo "file /lib/firmware/brcm/${f##*/} $f 644 0 0"; done
echo "dir /ml 755 0 0"
find "$S" -mindepth 1 -type d -printf 'dir /ml/%P %m 0 0\n'
find "$S" -mindepth 1 -type f -printf 'file /ml/%P %p %m 0 0\n'
find "$S" -mindepth 1 -type l -printf 'slink /ml/%P %l 777 0 0\n'
