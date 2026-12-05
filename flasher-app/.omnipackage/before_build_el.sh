#!/usr/bin/env bash
set -xEeuo pipefail

repo=crb
dnf repolist --all | grep -q '^powertools' && repo=powertools
dnf install -y --enablerepo="$repo" libxkbcommon-x11-devel
exec "$(dirname "$0")/install_rust.sh"
