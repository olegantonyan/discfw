#!/usr/bin/env bash
set -xEeuo pipefail

RUST_VERSION=1.100.1

target=$(uname -m)-unknown-linux-gnu
dir=$(mktemp -d)
for c in rustc cargo rust-std; do
    curl -fsSL "https://static.rust-lang.org/dist/$c-$RUST_VERSION-$target.tar.xz" | tar -xJ -C "$dir"
    "$dir/$c-$RUST_VERSION-$target/install.sh" --prefix=/usr --disable-ldconfig
done
rm -rf "$dir"
