# wallfold-record

Build from the repository root with Qt, CMake and Ninja. MP4 output needs ffmpeg with libx264.

```sh
cmake -S . -B build -G Ninja -DWALLFOLD_RECORDER=ON
cmake --build build
build/tools/record/wallfold-record --qml build/.qsb/Picker.qml --script timeline.json --out launch.mp4 --size 1920x1080 --fps 60 --dpr 1 -- /absolute/path/to/copied-picker.json
```

Use a copy of picker.json with a disposable result path. Keep the original absolute files path.
Only use trusted QML and scripts. Local XHR reads and writes default to enabled, as does
QSG_TRANSIENT_IMAGES. Arguments after `--` follow the executable name in Qt.application.arguments.
Avoid finish() and back() at the top level.

Example timeline.json

```json
{"duration":4,"steps":[
  {"t":1,"js":"win.cycleLayout(1)"},
  {"t":2.2,"js":"win.activeView.incrementCurrentIndex()"},
  {"t":3,"js":"rec.overlay('Rectangle { anchors.fill: parent; color: \"black\"; NumberAnimation on opacity { from: 0; to: 0.8; duration: 1000 } }')"}
]}
```

Steps run once in the root context on the first frame at or after t, before duration.
rec.overlay returns a high-z Item and supplies a QtQuick import for snippets without imports.
Frame i samples i/fps with cumulative rounding to Qt milliseconds. Each frame takes at least
one frame interval. Slow rendering stretches recording time. Async image readiness and wall
clock events can vary. The log reports zero-based frames with loading Images, including hidden ones.

Qt's offscreen platform needs a working OpenGL context (on Linux this can require DISPLAY).
The original Window stays hidden. Its initial visual children move to the render control's
content item. The original Window receives frameSwapped after readback. Use rec.overlay for
later additions. Native popups, additional windows and resizing during capture are unsupported.
An Item root also works. MP4 requires even dimensions and overwrites the target. DPR 2 renders
double resolution and downsamples with Lanczos. A directory output keeps full-resolution
PNGs starting at 000000.png. Use an empty directory to avoid stale frames.
