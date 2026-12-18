#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# usage: startup.sh [launches per picker]. Takes over the screen unless run offscreen.
# Both pickers are timed from a shell timestamp taken just before exec to the wall-clock
# time of their first frame, so exec, dynamic loading and QML loading all count.
set -euo pipefail
n=${1:-30}
[[ $n =~ ^[1-9][0-9]*$ ]] || { echo "Expected a positive launch count" >&2; exit 2; }
dir=$(dirname "$(readlink -f "$0")")/..
binary=${WALLFOLD_BINARY:-"$dir/build/wallfold-picker"}
cache="${XDG_CACHE_HOME:-$HOME/.cache}/wallfold/covers"
[[ -x $binary ]] || { echo "Missing executable: $binary" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT

export XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" XDG_CACHE_HOME="$tmp/cache"
mkdir -p "$XDG_CONFIG_HOME/wallfold" "$tmp/images" "$XDG_CACHE_HOME"
printf '[paths]\nroot=%s/images\ncovers=%s\n' "$tmp" "$tmp" > "$XDG_CONFIG_HOME/wallfold/config.ini"
cp "$cache/picker-files.json" "$tmp/"
picker_arg="$tmp/picker.json"
if [[ ${binary##*/} == wallfold ]]; then picker_arg=pick; fi

python3 -I - "$cache/picker.json" "$dir/qml" "$tmp" "$(dirname "$binary")/.qsb/shaders" <<'PY'
import json, sys
from pathlib import Path

config, source, tmp, shaders = map(Path, sys.argv[1:])
data = json.loads(config.read_text())
# Keep selections separate from the picked.json consumed by wallfold pick.
data["result"] = str(tmp / "result.json")
data["files"] = str(tmp / "picker-files.json")
(tmp / "picker.json").write_text(json.dumps(data))
qml = (source / "Picker.qml").read_text()
anchor = "root.forceActiveFocus();"
if qml.count(anchor) != 1:
    raise SystemExit("Cannot locate startup hook")
hook = """
        const firstFrame = () => {
            console.log("FIRST_FRAME " + Date.now());
            win.frameSwapped.disconnect(firstFrame);
            const timer = Qt.createQmlObject("import QtQuick; Timer {}", win);
            timer.interval = 1500;
            timer.triggered.connect(() => Qt.exit(0));
            timer.start();
        };
        win.frameSwapped.connect(firstFrame);
"""
(tmp / "Picker.qml").write_text(qml.replace(anchor, anchor + hook))
(tmp / "shaders").symlink_to(shaders.resolve(strict=True))
PY

export QML_XHR_ALLOW_FILE_READ=1 QML_XHR_ALLOW_FILE_WRITE=1 QSG_TRANSIENT_IMAGES=1
export QSG_RHI_PIPELINE_CACHE_LOAD="$tmp/pipeline.bin" QSG_RHI_PIPELINE_CACHE_SAVE="$tmp/pipeline.bin"
export QT_FORCE_STDERR_LOGGING=1 QT_MESSAGE_PATTERN='%{message}'
export LC_NUMERIC=C

measure() {
    local name=$1 frame start
    shift
    if ! /usr/bin/time -f %M -o "$tmp/rss" timeout 3s "$@" >"$tmp/log" 2>&1; then
        cat "$tmp/log" >&2
        echo "$name failed or timed out" >&2
        exit 1
    fi
    frame=$(awk '$1 == "FIRST_FRAME" {print $2; exit}' "$tmp/log")
    if [[ ! $frame =~ ^[0-9]+$ ]]; then
        cat "$tmp/log" >&2
        echo "No first frame from $name" >&2
        exit 1
    fi
    start=$(awk '$1 == "START" {print $2; exit}' "$tmp/log")
    [[ $start =~ ^[0-9]+$ ]] || { echo "Missing exec timestamp" >&2; exit 1; }
    frame=$((frame - start / 1000))
    echo "$frame $(<"$tmp/rss")" >> "$tmp/$name"
}

for ((i=1; i<=n; i++)); do
    echo "Pair $i/$n" >&2
    measure qml6 bash -c 'echo "START ${EPOCHREALTIME/./}"; exec qml6 "$@"' bash "$tmp/Picker.qml" -- "$tmp/picker.json"
    WALLFOLD_BENCH=1 measure compiled bash -c 'echo "START ${EPOCHREALTIME/./}"; exec "$@"' bash "$binary" "$picker_arg"
done

python3 -I - "$tmp" <<'PY'
import math, statistics, sys
from pathlib import Path

print("picker     first frame ms     peak RSS KiB")
print("            median    p95    median      p95")
for name in ("qml6", "compiled"):
    rows = (Path(sys.argv[1]) / name).read_text().splitlines()
    times, rss = zip(*(map(int, row.split()) for row in rows))
    def p95(values):
        return sorted(values)[math.ceil(0.95 * len(values)) - 1]
    print(f"{name:10} {statistics.median(times):7.1f} {p95(times):6} "
          f"{statistics.median(rss):9.1f} {p95(rss):8}")
PY
