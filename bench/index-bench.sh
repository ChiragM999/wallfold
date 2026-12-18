#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Usage: index-bench.sh <image directory> [wallfold binary]
set -euo pipefail
root=$(realpath -e -- "${1:?Expected an image directory}")
binary=${2:-"$(dirname "$(readlink -f "$0")")/../build/wallfold"}
[[ -d "$root" && -x "$binary" ]] || { echo "Check directory and binary paths" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
export HOME="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache" XDG_STATE_HOME="$tmp/state"
mkdir -p "$XDG_CONFIG_HOME/wallfold"
ln -s -- "$root" "$tmp/images"
printf '[paths]\nroot=~/images\n' > "$XDG_CONFIG_HOME/wallfold/config.ini"
for pass in cold warm; do
    /usr/bin/time -f "$pass: wall %es  user %Us  system %Ss  peak RSS %M KiB" "$binary" index
done
