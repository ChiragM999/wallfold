#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# usage: variant.sh <qml file> [launches]   First-frame time of one QML file under qml6,
# from a shell timestamp before exec. Use a QML variant with a FIRST_FRAME hook and a timed exit.
# Takes over the screen for ~1 s per launch. Prints the median and min in ms.
set -uo pipefail
qml=$1; n=${2:-8}
tmp=$(mktemp -d); trap 'rm -r -- "$tmp"' EXIT
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); d["result"]=sys.argv[2]+"/r.json"; json.dump(d,open(sys.argv[2]+"/p.json","w"))' \
    "${XDG_CACHE_HOME:-$HOME/.cache}/wallfold/covers/picker.json" "$tmp"
export QML_XHR_ALLOW_FILE_READ=1 QSG_TRANSIENT_IMAGES=1 QT_FORCE_STDERR_LOGGING=1 QT_MESSAGE_PATTERN='%{message}'
export QSG_RHI_PIPELINE_CACHE_LOAD="${XDG_CACHE_HOME:-$HOME/.cache}/wallfold/covers/pipeline.bin"
for _ in $(seq "$n"); do
    bash -c 'echo "START ${EPOCHREALTIME/./}"; exec qml6 "$@"' bash "$qml" -- "$tmp/p.json" > "$tmp/log" 2>&1
    awk '$1=="START"{s=int($2/1000)} $1=="FIRST_FRAME"{print $2-s; exit}' "$tmp/log"
done | sort -n | awk '{a[NR]=$1} END{if(!NR){print "no frames"; exit 1} printf "median %d  min %d  (n=%d)\n", a[int((NR+1)/2)], a[1], NR}'
