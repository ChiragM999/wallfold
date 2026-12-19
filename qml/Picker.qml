// SPDX-License-Identifier: GPL-3.0-or-later
// Layouts (Tab cycles): "flow" cover-flow line, "strip" flat filmstrip with a big centre card,
// "stack" a pile where each further card peeks out from behind the one in front, "deck" a tilted
// card pile, "diagonal" neighbours tucked up-left and down-right, "dock" big card over a thumbnail
// row, "editorial" huge serif type with a diagonal thumbnail rail, "onescreen" album row + image carousel.
// Esc saves picker settings without choosing an album or wallpaper.
import QtQuick
import QtQuick.Window
import QtQuick.Effects

Window {
    id: win
    title: "Wallpaper albums"
    visibility: Window.FullScreen
    flags: Qt.FramelessWindowHint
    color: "black"

    property var cfg: ({ albums: [], current: 0, currentFile: "", result: "", layout: "flow" })
    property string layout: "flow"
    property string slideshow: ""
    property var intervals: ["5m", "15m", "30m", "1h", "1d"]
    property string cards: "name"
    property var shuffled: null
    property bool inAlbum: false
    property bool peek: false
    property int albumIndex: 0
    property var imageModel: []
    // Per-album file lists (cfg.files). Not needed for the first frame, so read after it.
    property var lists: null
    // Only the view on screen (or fading out) has a model, so hidden layouts build no cards.
    // A view that gets its model back resets its index; `switching` stops that reaching albumIndex.
    property bool switching: false
    // +1 when the album moved forward (round the loop), -1 back; title and card transitions follow it.
    property int albumDir: 1
    property int prevAlbum: 0
    onAlbumIndexChanged: {
        const n = cfg.albums.length, d = n ? ((albumIndex - prevAlbum) % n + n) % n : 0;
        if (d) albumDir = d <= n / 2 ? 1 : -1;
        prevAlbum = albumIndex;
    }
    onSettledChanged: {
        if (settled && !lists) {
            if (oneScreen) loadImages();
            else readLists(true);
        }
    }
    // Off until the first frame is on screen: views are created before the window has its size,
    // and their Behaviors would otherwise animate cards in from the top-left corner.
    property bool settled: false
    onFrameSwapped: {
        if (!settled) Qt.callLater(() => win.settled = true);
    }
    readonly property var layouts: ["flow", "strip", "stack", "deck", "diagonal", "dock", "editorial", "onescreen"]
    readonly property var layoutNames: ({ flow: "Cover flow", strip: "Strip", stack: "Stack", deck: "Deck",
                                          diagonal: "Diagonal", dock: "Dock", editorial: "Editorial", onescreen: "One screen" })
    readonly property var titleModes: ({ flow: "slide", strip: "slide", stack: "fade", deck: "rise",
                                         diagonal: "rise", dock: "fade", editorial: "rise", onescreen: "fade" })
    readonly property bool isStrip: ["strip", "stack", "deck", "diagonal", "dock", "editorial"].indexOf(layout) >= 0
    readonly property var albumsView: isStrip ? albumStrip : albums
    readonly property var imagesView: isStrip ? imageStrip : images
    readonly property bool oneScreen: layout === "onescreen"
    readonly property bool imageMode: oneScreen || inAlbum
    readonly property var album: cfg.albums.length ? cfg.albums[albumIndex] : null
    readonly property real cardW: Math.min(width * 0.44, 900) * (oneScreen ? 0.86 : 1)
    readonly property real cardH: cardW * 9 / 16
    readonly property var activeView: imageMode ? imagesView : albumsView
    readonly property string focusedScreen: imageMode && imageModel.length && imagesView.currentIndex >= 0
                                            ? imageModel[Math.min(imagesView.currentIndex, imageModel.length - 1)].screen : ""
    readonly property string focusedFile: imageMode && imageModel.length && imagesView.currentIndex >= 0
                                          ? imageModel[Math.min(imagesView.currentIndex, imageModel.length - 1)].file : ""

    function fileUrl(path) {
        return path ? String(Qt.url("file://" + path.split("/").map(encodeURIComponent).join("/"))) : "";
    }

    Component.onCompleted: {
        const args = Qt.application.arguments;
        const req = new XMLHttpRequest();
        req.open("GET", fileUrl(args[args.length - 1]), false);
        req.send();
        switching = true;
        cfg = JSON.parse(req.responseText);
        albumIndex = cfg.current;
        slideshow = cfg.slideshow || "";
        cards = cfg.cards || "name";
        layout = layouts.indexOf(cfg.layout) >= 0 ? cfg.layout : "flow";
        syncAlbumViews();
        switching = false;
        if (oneScreen && cards === "name") loadImages();
        root.forceActiveFocus();
    }

    property bool finishing: false
    function finish(choice) {
        if (finishing) return;
        finishing = true;
        choice.layout = layout;
        choice.cards = cards;
        if (slideshow !== (cfg.slideshow || "")) choice.slideshow = slideshow || "off";
        const req = new XMLHttpRequest();
        req.onreadystatechange = () => {
            if (req.readyState === XMLHttpRequest.DONE) Qt.quit();
        };
        req.open("PUT", fileUrl(cfg.result));
        req.send(JSON.stringify(choice));
    }

    function readLists(async) {
        const req = new XMLHttpRequest();
        if (async) req.onreadystatechange = () => {
            if (req.readyState === XMLHttpRequest.DONE && !lists) lists = JSON.parse(req.responseText);
        };
        req.open("GET", fileUrl(cfg.files), async);
        req.send();
        if (!async) lists = JSON.parse(req.responseText);
    }

    function cycleSlideshow() {
        const seconds = text => parseInt(text, 10) * ({ s: 1, m: 60, h: 3600, d: 86400 })[text.slice(-1)] || 0;
        slideshow = intervals.find(step => seconds(step) > seconds(slideshow)) || "";
    }

    function cardFiles() {
        const files = lists.albums[album.name] || [];
        if (cards === "name") return files;
        if (!shuffled) shuffled = new Map();
        if (!shuffled.has(album.name)) {
            const order = files.slice();
            for (let i = order.length - 1; i > 0; --i) {
                const j = Math.floor(Math.random() * (i + 1));
                const item = order[i];
                order[i] = order[j];
                order[j] = item;
            }
            shuffled.set(album.name, order);
        }
        return shuffled.get(album.name);
    }

    function toggleCards() {
        const file = focusedFile;
        cards = cards === "name" ? "random" : "name";
        if (imageMode && !albumSwap.leaving) loadImages(file);
    }

    function loadImages(focusFile) {
        if (!lists) readLists(false);
        // Match the copy key in copies.cpp, keeping the original for missing copies and the result.
        const noPreview = new Set(lists.noPreview), noScreen = new Set(lists.noScreen);
        imageModel = cardFiles().map(r => {
            const f = lists.root + "/" + r;
            const copy = Qt.md5(r).substring(0, 16) + ".jpg";
            return { file: f, badge: f === cfg.currentFile ? "showing" : "",
                     cover: noPreview.has(r) ? f : lists.previews + "/" + copy,
                     screen: noScreen.has(r) ? f : lists.screens + "/" + copy };
        });
        placeImages(Math.max(0, imageModel.findIndex(m => m.file === (focusFile || cfg.currentFile))));
    }

    // Puts both image views on `at` without animating: after a model change they start at 0, and
    // animating from there scrolled every card across the screen.
    function placeImages(at) {
        imageStrip.jump = true;
        images.currentIndex = at;
        if (images.count) images.positionViewAtIndex(at, PathView.Center);
        imageStrip.currentIndex = at;
        imageStrip.jump = false;
    }

    function setAlbum(i) {
        const n = cfg.albums.length;
        albumIndex = ((i % n) + n) % n;
        syncAlbumViews();
        if (!oneScreen) return;
        if (!settled) loadImages();
        else if (!albumSwap.leaving) albumSwap.restart();  // it loads the latest album when the old cards are out
    }

    // One-screen album change: the old cards dip out, the new album is placed at its wallpaper,
    // and its cards come in from the side the album moved to.
    SequentialAnimation {
        id: albumSwap
        property bool leaving: false
        ScriptAction { script: albumSwap.leaving = true }
        ParallelAnimation {
            NumberAnimation { target: images; property: "swapFade"; to: 0; duration: 100; easing.type: Easing.InQuad }
            NumberAnimation { target: images; property: "swapShift"; to: -win.albumDir * 40; duration: 100; easing.type: Easing.InQuad }
        }
        ScriptAction { script: { albumSwap.leaving = false; win.loadImages(); images.swapShift = win.albumDir * 70; } }
        ParallelAnimation {
            NumberAnimation { target: images; property: "swapFade"; to: 1; duration: 220; easing.type: Easing.OutCubic }
            NumberAnimation { target: images; property: "swapShift"; to: 0; duration: 300; easing.type: Easing.OutCubic }
        }
    }

    function syncAlbumViews() {
        albums.currentIndex = albumIndex;
        albumStrip.currentIndex = albumIndex;
    }

    function openAlbum() { inAlbum = true; loadImages(); }

    function back() {
        if (inAlbum && !oneScreen) {
            switching = true;
            inAlbum = false;
            syncAlbumViews();
            switching = false;
        } else finish({});
    }

    function cycleLayout(step) {
        // Keep the focused wallpaper when switching layouts inside an album.
        const at = imagesView.currentIndex, n = layouts.length;
        switching = true;
        layout = layouts[(layouts.indexOf(layout) + step + n) % n];
        if (inAlbum) placeImages(at);
        if (oneScreen) inAlbum = false;
        syncAlbumViews();
        switching = false;
        if (oneScreen) loadImages();
    }

    function jump(ch) {
        const n = cfg.albums.length;
        for (let i = 1; i <= n; i++) {
            const j = (albumIndex + i) % n;
            if (cfg.albums[j].name.toLowerCase().startsWith(ch)) { setAlbum(j); return; }
        }
    }

    Item {
        id: root
        anchors.fill: parent
        enabled: !win.finishing

        Keys.onReleased: event => { if (event.key === Qt.Key_Control) win.peek = false; }
        Keys.onPressed: event => {
            const k = event.key;
            if (k === Qt.Key_Control) { win.peek = true; return; }
            if (k === Qt.Key_Left) win.activeView.decrementCurrentIndex();
            else if (k === Qt.Key_Right) win.activeView.incrementCurrentIndex();
            else if (k === Qt.Key_Up && win.oneScreen) win.setAlbum(win.albumIndex - 1);
            else if (k === Qt.Key_Down && win.oneScreen) win.setAlbum(win.albumIndex + 1);
            else if (k === Qt.Key_F5 && !event.isAutoRepeat) win.cycleSlideshow();
            else if (k === Qt.Key_F6 && win.imageMode && !event.isAutoRepeat) win.toggleCards();
            else if (k === Qt.Key_Tab) win.cycleLayout(1);
            else if (k === Qt.Key_Backtab) win.cycleLayout(-1);
            else if (k === Qt.Key_Return || k === Qt.Key_Enter) {
                if (!win.imageMode) win.openAlbum();
                else if (win.focusedFile) win.finish({ album: win.album.name, file: win.focusedFile });
            } else if (k === Qt.Key_Space) win.finish({ album: win.album.name });
            else if (k === Qt.Key_Escape || k === Qt.Key_Backspace) win.back();
            else if (k === Qt.Key_Home) win.activeView.currentIndex = 0;
            else if (k === Qt.Key_End) win.activeView.currentIndex = win.activeView.count - 1;
            else if (!win.inAlbum) {
                const ch = event.text.toLowerCase();
                if (ch.length === 1 && ch >= "a" && ch <= "z") win.jump(ch);
            }
        }

        // The indexer pre-blurs a small copy (cfg.backdrop) whenever
        // the wallpaper changes; a live GPU blur cost ~28 MB and ~50 ms on the first frame.
        // Without that file, fall back to blurring the 1024 px preview here.
        Image {
            anchors.fill: parent
            visible: !!win.cfg.backdrop
            source: win.fileUrl(win.cfg.backdrop)
            fillMode: Image.PreserveAspectCrop
        }
        Image {
            id: shot
            anchors.fill: parent
            source: win.cfg.backdrop ? "" : win.fileUrl(win.cfg.currentPreview || win.cfg.currentFile)
            sourceSize.width: 320
            fillMode: Image.PreserveAspectCrop
            visible: false
        }
        MultiEffect {
            anchors.fill: parent
            visible: !win.cfg.backdrop
            source: shot
            blurEnabled: true
            blur: 1.0
            blurMax: 64
            brightness: -0.2
            saturation: 0.1
        }

        // Live preview: the focused wallpaper, sharp and full screen. Changes cross-fade
        // (fade.frag), with the new wallpaper settling from a slight zoom.
        // `shown` is what is on screen; `next` loads the target and only fades in once decoded,
        // so a slow decode never swaps in an image that was not asked for.
        Item {
            id: live
            anchors.fill: parent
            visible: win.imageMode
            property string target: ""
            property var shown: liveA
            property var next: liveB
            function commit() {
                // Finish the running fade at once: the incoming image becomes the shown one.
                warpAnim.stop();
                const t = shown; shown = next; next = t;
                warp.progress = 0;
            }
            function tryStart() {
                if (next.status !== Image.Ready || String(next.source) !== win.fileUrl(target)) return;
                warp.progress = 0;
                warpAnim.restart();
            }
            Timer {
                id: settle
                interval: 120
                onTriggered: {
                    const t = win.focusedScreen;
                    if (t === live.target) return;
                    if (warpAnim.running) live.commit();
                    live.target = t;
                    if (!t) { liveA.source = ""; liveB.source = ""; return; }  // left the album: free both
                    if (String(live.shown.source) === win.fileUrl(t)) return;  // already on screen
                    live.next.source = win.fileUrl(t);
                    live.tryStart();
                }
            }
            Connections {
                target: win
                function onFocusedScreenChanged() { settle.restart(); }
            }
            Image { id: liveA; visible: false; cache: false; asynchronous: true; sourceSize.width: 1920
                    onStatusChanged: if (live.next === liveA) live.tryStart() }
            Image { id: liveB; visible: false; cache: false; asynchronous: true; sourceSize.width: 1920
                    onStatusChanged: if (live.next === liveB) live.tryStart() }
            ShaderEffect {
                id: warp
                anchors.fill: parent
                property variant srcA: live.shown
                property variant srcB: live.next
                property real progress: 0
                property real hasA: live.shown.status === Image.Ready ? 1 : 0
                property real aspA: live.shown.implicitWidth / Math.max(1, live.shown.implicitHeight)
                property real aspB: live.next.implicitWidth / Math.max(1, live.next.implicitHeight)
                property real aspS: width / Math.max(1, height)
                visible: hasA > 0 || warpAnim.running
                fragmentShader: "shaders/fade.frag.qsb"
                NumberAnimation on progress {
                    id: warpAnim; running: false; from: 0; to: 1; duration: 450; easing.type: Easing.OutCubic
                    onFinished: live.commit()
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            color: "#000000"
            opacity: win.peek ? 0 : win.imageMode ? (win.layout === "dock" ? 0.0 : 0.38) : 0.3
            Behavior on opacity { NumberAnimation { duration: 180 } }
        }
        // Dock filmstrip: no overall dimming, just a shade under the strip so it stays readable.
        Rectangle {
            anchors.fill: parent
            visible: opacity > 0
            opacity: win.imageMode && win.layout === "dock" && !win.peek ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 180 } }
            gradient: Gradient {
                GradientStop { position: 0.55; color: "#00000000" }
                GradientStop { position: 1.0; color: "#c8000000" }
            }
        }
        MouseArea { anchors.fill: parent; onClicked: win.back() }

        Item {
            id: ui
            anchors.fill: parent
            opacity: win.peek ? 0 : 1
            Behavior on opacity { NumberAnimation { duration: 180 } }

            CoverFlow {
                id: albums
                model: shown || visible ? win.cfg.albums : []
                syncImages: true
                shown: !win.imageMode && !win.isStrip
                onCurrentIndexChanged: if (shown && !win.switching) win.albumIndex = currentIndex
                onActivated: win.openAlbum()
            }
            CoverFlow {
                id: images
                model: shown || visible ? win.imageModel : []
                shown: win.imageMode && !win.isStrip
                cy: height * (win.oneScreen ? 0.58 : 0.5)
                onActivated: win.finish({ album: win.album.name, file: win.focusedFile })
            }

            Strip {
                id: albumStrip
                model: shown || visible ? win.cfg.albums : []
                syncImages: true
                shown: !win.imageMode && win.isStrip
                mode: win.isStrip ? win.layout : "strip"
                onCurrentIndexChanged: if (shown && !win.switching) win.albumIndex = currentIndex
                onActivated: win.openAlbum()
            }
            Strip {
                id: imageStrip
                model: shown || visible ? win.imageModel : []
                shown: win.imageMode && win.isStrip
                mode: win.isStrip ? win.layout : "strip"
                imagesList: true
                albumName: win.album ? win.album.name : ""
                onActivated: win.finish({ album: win.album.name, file: win.focusedFile })
            }

            // One-screen layout: album strip along the top; Up/Down switches album. A PathView so the
            // row loops: past the last album comes the first, and both sides of the focus stay filled.
            PathView {
                id: albumRow
                // Chip width plus gap; an odd number of slots keeps the focused chip centred.
                readonly property real step: 236
                readonly property int slots: Math.min(count, 11)
                visible: opacity > 0
                opacity: win.oneScreen ? 1 : 0
                Behavior on opacity { enabled: win.settled; NumberAnimation { duration: 220 } }
                y: 56
                width: parent.width
                height: 170
                interactive: false
                model: visible || win.oneScreen ? win.cfg.albums : []
                currentIndex: win.albumIndex
                // A new model resets the index; re-apply the binding.
                onCountChanged: currentIndex = Qt.binding(() => win.albumIndex)
                pathItemCount: slots
                preferredHighlightBegin: 0.5
                preferredHighlightEnd: 0.5
                highlightRangeMode: PathView.StrictlyEnforceRange
                highlightMoveDuration: win.settled ? 260 : 0
                path: Path {
                    startX: albumRow.width / 2 - albumRow.slots * albumRow.step / 2
                    startY: albumRow.height / 2
                    PathLine { x: albumRow.width / 2 + albumRow.slots * albumRow.step / 2; y: albumRow.height / 2 }
                }
                delegate: Item {
                    id: chip
                    required property var modelData
                    required property int index
                    readonly property bool sel: index === win.albumIndex
                    width: 220
                    height: 170
                    opacity: sel ? 1 : 0.55
                    scale: sel ? 1 : 0.88
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    Behavior on scale { NumberAnimation { duration: 200 } }
                    RoundedImage {
                        id: chipImg
                        width: 220
                        height: 124
                        src: albumRow.visible ? chip.modelData.cover : ""
                        decodeWidth: 480
                        loadAsync: !chip.sel
                        radius: 12
                        border: chip.sel ? "#e6ffffff" : "#26ffffff"
                    }
                    Text {
                        anchors { top: chipImg.bottom; topMargin: 10; horizontalCenter: chipImg.horizontalCenter }
                        width: chipImg.width
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: chip.modelData.name + "  ·  " + chip.modelData.count
                        color: "#ffffff"
                        font.pixelSize: 14
                        font.weight: chip.sel ? Font.DemiBold : Font.Normal
                    }
                    MouseArea { anchors.fill: parent; onClicked: win.setAlbum(chip.index) }
                }
            }

            Column {
                visible: win.layout !== "editorial"
                anchors.horizontalCenter: parent.horizontalCenter
                y: win.isStrip && win.activeView.film ? win.activeView.cy - win.activeView.bigH / 2 - 100
                   : win.activeView.cy + (win.isStrip ? win.activeView.bigH : win.cardH) / 2 + 44
                spacing: 6
                TitleSwap {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !win.oneScreen
                    width: win.width * 0.8
                    height: implicitHeight
                    horizontalAlignment: Text.AlignHCenter
                    text: win.album ? win.album.name : ""
                    mode: win.titleModes[win.layout]
                    dir: win.albumDir
                    color: "#ffffff"
                    font.pixelSize: 40
                    font.weight: Font.DemiBold
                }
                TitleSwap {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: win.width * 0.8
                    height: implicitHeight
                    horizontalAlignment: Text.AlignHCenter
                    text: !win.album ? "" : win.imageMode ? (win.imagesView.currentIndex + 1) + " of " + win.imagesView.count
                                                          : win.album.count + " wallpapers"
                    // The image counter changes on every step; only album changes animate.
                    mode: win.imageMode ? "none" : win.titleModes[win.layout]
                    dir: win.albumDir
                    delay: 50
                    color: "#b3ffffff"
                    font.pixelSize: 19
                }
            }

            Text {
                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter; bottomMargin: 36 }
                width: Math.max(0, parent.width - 48)
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: "F5  slideshow: " + (win.slideshow ? "every " + win.slideshow : "Off") + "      "
                      + (win.imageMode ? "F6  cards: " + (win.cards === "random" ? "Random" : "By name") + "      " : "")
                      + (win.oneScreen ? "↑ ↓  album      ←  →  wallpaper      Enter  set      Space  shuffle album      A–Z  jump"
                       : win.inAlbum ? "←  →  browse      Enter  set wallpaper      Esc  back to albums"
                       : "←  →  move      Enter  open album      Space  shuffle album      A–Z  jump")
                      + "      Ctrl  peek      Tab / Shift+Tab  layout: " + win.layoutNames[win.layout]
                color: "#80ffffff"
                font.pixelSize: 14
            }
        }
    }

    component RoundedImage: Item {
        id: ri
        property string src
        property int decodeWidth: 1280
        property real radius: 20
        property color border: "#26ffffff"
        property bool loadAsync: true
        // -1..1: shifts the photo inside its frame (parallax as the card moves across the screen).
        property real parallax: 0
        Rectangle { anchors.fill: parent; radius: ri.radius; color: "#1affffff" }
        Image {
            id: riImg
            visible: false
            source: win.fileUrl(ri.src)
            sourceSize.width: ri.decodeWidth
            asynchronous: ri.loadAsync
        }
        ShaderEffect {
            anchors.fill: parent
            property variant source: riImg
            property point px: Qt.point(width, height)
            property real radius: ri.radius
            property real imgAspect: riImg.implicitWidth / Math.max(1, riImg.implicitHeight)
            property real parallax: Math.max(-1, Math.min(1, ri.parallax))
            property real extra: 0.16
            fragmentShader: "shaders/rounded.frag.qsb"
            visible: opacity > 0
            opacity: riImg.status === Image.Ready ? 1 : 0
            Behavior on opacity { enabled: win.settled; NumberAnimation { duration: 180 } }
        }
        Rectangle { anchors.fill: parent; radius: ri.radius; color: "transparent"; border.width: 2; border.color: ri.border }
    }

    // Title text that swaps with a short exit and a longer entrance when `text` changes.
    //   rise   slides vertically (up when moving forward), clipped to its box
    //   slide  slides sideways in the direction of travel
    //   fade   fades in while its letters close up from wide spacing
    //   none   changes at once
    // A change during the exit only replaces the incoming text, so fast scrolling cannot keep
    // restarting the exit and leave the title blank.
    component TitleSwap: Item {
        id: ts
        property string text
        property string mode: "rise"
        property int dir: 1
        property int delay: 0
        property alias maximumLineCount: tsText.maximumLineCount
        property alias elide: tsText.elide
        property alias wrapMode: tsText.wrapMode
        property alias font: tsText.font
        property alias color: tsText.color
        property alias horizontalAlignment: tsText.horizontalAlignment
        property bool leaving: false
        readonly property real dy: mode === "rise" ? height * 0.7 : 0
        readonly property real dx: mode === "slide" ? 60 : 0
        clip: mode === "rise"
        implicitHeight: tsText.implicitHeight
        implicitWidth: tsText.implicitWidth
        onTextChanged: {
            if (mode !== "none" && win.settled) {
                if (!leaving) swap.restart();
                return;
            }
            swap.stop();
            leaving = false;
            tsText.text = text;
            tsText.x = 0; tsText.y = 0; tsText.opacity = 1; tsText.scale = 1; tsText.font.letterSpacing = 0;
        }
        Component.onCompleted: tsText.text = text
        Text { id: tsText; width: parent.width; wrapMode: Text.WordWrap; lineHeight: 0.9 }
        SequentialAnimation {
            id: swap
            ScriptAction { script: ts.leaving = true }
            ParallelAnimation {
                NumberAnimation { target: tsText; property: "x"; to: -ts.dir * ts.dx; duration: 90; easing.type: Easing.InQuad }
                NumberAnimation { target: tsText; property: "y"; to: -ts.dir * ts.dy; duration: 90; easing.type: Easing.InQuad }
                NumberAnimation { target: tsText; property: "opacity"; to: 0; duration: 90 }
            }
            ScriptAction { script: {
                ts.leaving = false;
                tsText.text = ts.text;
                tsText.x = ts.dir * ts.dx;
                tsText.y = ts.dir * ts.dy;
                if (ts.mode === "fade") { tsText.scale = 0.97; tsText.font.letterSpacing = ts.font.pixelSize * 0.15; }
            } }
            PauseAnimation { duration: ts.delay }
            ParallelAnimation {
                NumberAnimation { target: tsText; properties: "x,y"; to: 0; duration: 260; easing.type: Easing.OutCubic }
                NumberAnimation { target: tsText; property: "opacity"; to: 1; duration: 200 }
                NumberAnimation { target: tsText; property: "scale"; to: 1; duration: 260; easing.type: Easing.OutCubic }
                NumberAnimation { target: tsText; property: "font.letterSpacing"; to: 0; duration: 320; easing.type: Easing.OutCubic }
            }
        }
    }

    component CardWheel: WheelHandler {
        property int remainder: 0
        onWheel: event => {
            const delta = event.angleDelta.y + event.angleDelta.x;
            if (!delta) return;
            remainder += delta;
            while (remainder <= -120) {
                remainder += 120;
                parent.incrementCurrentIndex();
            }
            while (remainder >= 120) {
                remainder -= 120;
                parent.decrementCurrentIndex();
            }
        }
    }

    // Card layouts driven by the index distance k from the focused card; x, y, width and
    // rotation all animate, so every move is one smooth motion and the focus lands exactly.
    //   strip      one flat row, the focused card big, the others shrinking with distance
    //   stack      the same cards piled behind the focused one, each peeking out by a sliver
    //   deck       a tilted pile; moving on flicks the top card off to the left, back brings it home
    //   diagonal   the previous card tucked up-left and the next down-right; moving slides along the diagonal
    //   dock       a big card over a row of small thumbnails; the next thumbnail grows up into the big slot
    //   editorial  huge serif type top-left; the cards climb in diagonal steps from under the type
    //              to the top-right, so moving on sends the focused card down-left and smaller
    component Strip: Item {
        id: strip
        property bool shown: true
        property string mode: "strip"
        property bool syncImages: false
        property bool imagesList: false
        property string albumName: ""
        property var model: []
        property int currentIndex: 0
        readonly property int count: model.length
        // Rotate the pool with the focus, even across the album boundary. Only hidden
        // slots change images, so cards staying in view keep their running animations.
        property int centerSlot: 0
        // True while placeImages() moves the focus; the cards jump there instead of animating.
        property bool jump: false
        property int dir: 1
        property int prevIndex: 0
        onCurrentIndexChanged: {
            const d = count ? ((currentIndex - prevIndex) % count + count) % count : 0;
            if (d) {
                dir = d <= count / 2 ? 1 : -1;
                centerSlot += dir > 0 ? d : d - count;
            }
            prevIndex = currentIndex;
        }
        signal activated()
        readonly property real aspect: 16 / 9
        readonly property bool editorial: mode === "editorial"
        readonly property bool dock: mode === "dock"
        // Dock in image mode: no big card; the sharp full-screen background is the preview and the
        // wallpapers run along the bottom as a filmstrip, the focused one slightly larger.
        readonly property bool film: dock && imagesList
        readonly property bool diagonal: mode === "diagonal"
        readonly property real bigW: editorial ? Math.min(width * 0.34, 700)
                                   : mode === "strip" ? Math.min(width * 0.44, 900)
                                   : film ? thumbW * 1.4
                                   : diagonal || dock ? Math.min(width * 0.5, 1020)
                                   : Math.min(width * 0.48, 990)
        readonly property real bigH: bigW / aspect
        // The focused card is centred on screen; dock sits a little higher to leave room for its row.
        readonly property real cy: film ? height - 170 : height * (dock ? 0.43 : editorial ? 0.47 : 0.5)
        readonly property real thumbW: Math.min(width * 0.085, 180)
        readonly property real rowY: cy + bigH / 2 + 150 + thumbW / aspect / 2  // centre of the dock row
        readonly property real centerX: width * (editorial ? 0.64 : 0.5)
        readonly property real gap: 18
        readonly property real sliver: Math.min(width * 0.045, 90)
        readonly property int reach: mode === "deck" ? 6 : mode === "stack" ? 6 : 9

        // Looped: past the last card comes the first. k (see the delegate) is the shortest signed
        // distance around the loop, so cards wrap where they are hidden or off screen.
        function incrementCurrentIndex() { if (count) currentIndex = (currentIndex + 1) % count; }
        function decrementCurrentIndex() { if (count) currentIndex = (currentIndex - 1 + count) % count; }
        // Editorial steps: card centres as fractions of the screen, from two below-left to two above-right.
        function edPos(k) {
            const steps = { "-2": [0.15, 0.87], "-1": [0.34, 0.72], "0": [0.64, 0.47], "1": [0.86, 0.29], "2": [1.0, 0.17] };
            if (k > 2) return [1.0 + 0.14 * (k - 2), 0.17 - 0.12 * (k - 2)];
            if (k < -2) return [0.15 - 0.19 * (-k - 2), 0.87 + 0.15 * (-k - 2)];
            return steps[String(k)];
        }
        function widthAt(k) {
            const d = Math.abs(k);
            if (mode === "stack") return bigW * Math.max(0.55, 1 - 0.08 * d);
            if (mode === "deck") return k < 0 ? bigW : bigW * (1 - 0.05 * Math.min(k, 4));
            if (editorial) return bigW * (d === 0 ? 1 : d === 1 ? (k < 0 ? 0.55 : 0.5) : 0.37);
            if (diagonal) return d === 0 ? bigW : bigW * 0.42;
            if (film) return d === 0 ? bigW : thumbW;
            if (dock) return d === 0 ? bigW : thumbW;
            return bigW * (d === 0 ? 1 : d === 1 ? 0.5 : d === 2 ? 0.38 : 0.3);
        }
        // Left edge of card k, relative to the focused card's left edge.
        function offset(k) {
            if (k === 0) return 0;
            const d = Math.abs(k);
            if (mode === "stack")
                return k > 0 ? bigW + d * sliver - widthAt(k) : -d * sliver;
            if (mode === "deck")
                return k > 0 ? (bigW - widthAt(k)) / 2 + Math.min(k, 4) * 30 : -bigW * 1.25;
            if (editorial) return edPos(k)[0] * width - centerX + bigW / 2 - widthAt(k) / 2;
            if (diagonal || dock) {
                // Centre offset, turned into a left edge relative to the focused card's left edge.
                const w = widthAt(k);
                const c = film ? Math.sign(k) * (bigW / 2 + 18 + thumbW / 2 + (d - 1) * (thumbW + 14))
                        : dock ? k * (thumbW + 16)
                               : Math.sign(k) * (bigW / 2 + w * 0.25 + 10 + (d - 1) * (w + 40));
                return c + bigW / 2 - w / 2;
            }
            const m = d - 1;  // cards strictly between
            const between = bigW * ((m >= 1 ? 0.5 : 0) + (m >= 2 ? 0.38 : 0) + Math.max(0, m - 2) * 0.3) + m * gap;
            return k > 0 ? bigW + gap + between : -(between + gap + widthAt(k));
        }
        function yOffset(k) {
            if (mode === "deck") return k > 0 ? -Math.min(k, 4) * 22 : k < 0 ? 50 : 0;
            if (editorial) return edPos(k)[1] * height - cy;
            // Neighbours tuck behind the focused card's corners rather than floating free.
            if (diagonal && k !== 0) return Math.sign(k) * (bigH * 0.5 + (Math.abs(k) - 1) * bigH * 0.42);
            if (dock && !film && k !== 0) return rowY - cy;
            return 0;
        }
        function tilt(k) {
            if (editorial) return -7;
            if (mode !== "deck" || k === 0) return 0;
            if (k < 0) return -14;
            return (k % 2 ? 1 : -1) * (1.5 + Math.min(k, 4));
        }
        function fade(k) {
            const d = Math.abs(k);
            if (mode === "deck") return k < 0 || k > 4 ? 0 : 1;
            if (mode === "stack") return d > reach - 1 ? 0 : 1;
            if (editorial) return d <= 1 ? 1 : d === 2 ? 0.45 : 0;
            if (diagonal) return d > 1 ? 0 : 1;
            if (dock) return Math.max(0.25, 1 - d * 0.09);
            return Math.max(0.2, 1 - d * 0.16);
        }
        function shade(k) {
            if (k === 0) return 0;
            if (mode === "stack") return Math.min(0.75, 0.22 + 0.1 * Math.abs(k));
            if (mode === "deck") return k > 0 ? Math.min(0.6, 0.15 * k) : 0;
            return 0;
        }

        anchors.fill: parent
        visible: opacity > 0
        opacity: shown ? 1 : 0
        enabled: shown
        Behavior on opacity { enabled: win.settled; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

        CardWheel {}

        Rectangle {
            visible: strip.dock && !strip.film
            x: strip.centerX - strip.thumbW / 2 - 6
            y: strip.rowY - strip.thumbW / strip.aspect / 2 - 6
            width: strip.thumbW + 12
            height: strip.thumbW / strip.aspect + 12
            radius: 16
            color: "transparent"
            border.width: 2
            border.color: "#e6ffffff"
            // The focused card's own thumbnail, so the slot under the big card is not a hole.
            RoundedImage {
                anchors { fill: parent; margins: 6 }
                radius: 12
                decodeWidth: 360
                src: strip.dock && strip.visible && strip.count ? strip.model[strip.currentIndex].cover : ""
                border: "#00000000"
            }
        }

        // Editorial typography (left side).
        Column {
            visible: strip.editorial
            x: strip.width * 0.07
            y: strip.height * 0.2
            // Ends a clear gap before the focused card's left-most corner (the card is tilted 7°,
            // so that corner reaches past its half-width); long names wrap instead of running under it.
            width: Math.min(strip.width * 0.42,
                            strip.centerX - strip.bigW / 2 * Math.cos(7 * Math.PI / 180)
                                - strip.bigH / 2 * Math.sin(7 * Math.PI / 180) - 72 - x)
            spacing: 14
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: strip.imagesList ? strip.albumName.toUpperCase()
                                       : "ALBUM  " + String(strip.currentIndex + 1).padStart(2, "0") + " / " + String(strip.count).padStart(2, "0")
                color: "#b3ffffff"
                font.pixelSize: 15
                font.letterSpacing: 4
            }
            TitleSwap {
                width: parent.width
                height: implicitHeight
                text: !strip.count ? "" : strip.imagesList ? String(strip.currentIndex + 1).padStart(2, "0")
                                                           : strip.model[strip.currentIndex].name
                color: "#ffffff"
                dir: strip.dir
                maximumLineCount: 3
                elide: Text.ElideRight
                wrapMode: Text.Wrap
                font.family: "Noto Serif"
                font.pixelSize: strip.imagesList ? strip.height * 0.2 : strip.height * 0.095
                font.weight: Font.Light
            }
            Text {
                text: !strip.count ? "" : strip.imagesList ? "of " + strip.count + " wallpapers"
                                                           : strip.model[strip.currentIndex].count + " wallpapers"
                color: "#b3ffffff"
                font.pixelSize: 18
            }
        }

        Item {
            id: rail
            anchors.fill: parent

            Repeater {
                id: rep
                // Keep one hidden slot beyond the maximum reach (9) on either side.
                model: Math.min(strip.count, 21)
                delegate: Item {
                    id: sc
                    required property int index
                    readonly property int modelIndex: strip.count ? (strip.currentIndex + k + strip.count) % strip.count : 0
                    readonly property var modelData: strip.model[modelIndex] ?? {}
                    readonly property int k: {
                        const n = rep.model;
                        if (!n) return 0;
                        const d = ((index - strip.centerSlot) % n + n) % n;
                        return d > n / 2 ? d - n : d;
                    }
                    readonly property int dist: Math.abs(k)
                    readonly property bool near: k >= -strip.reach && k <= strip.reach
                    readonly property bool isCurrent: k === 0
                    visible: near && opacity > 0.01
                    // Animate the card's centre and size, and derive x/y from them every frame. Animating
                    // y on its own chased a target that moved with the animated height, so a growing
                    // card sat up to ~130 px low until it settled.
                    property real cx: strip.centerX - strip.bigW / 2 + strip.offset(k) + strip.widthAt(k) / 2
                    property real dy: strip.yOffset(k)
                    width: strip.widthAt(k)
                    height: width / strip.aspect
                    x: cx - width / 2
                    y: strip.cy - height / 2 + dy
                    z: strip.mode === "deck" ? (k < 0 ? 200 : 100 - k) : 100 - dist
                    rotation: strip.tilt(k)
                    opacity: strip.fade(k)
                    // A slot that wraps from one end of the pool to the other must jump, not slide across.
                    Behavior on cx {
                        id: cxMove
                        enabled: win.settled && sc.near && !strip.jump
                        NumberAnimation { duration: Math.abs(cxMove.targetValue - sc.cx) > strip.width * 0.6 ? 0 : 360; easing.type: Easing.OutCubic }
                    }
                    Behavior on dy { enabled: win.settled && sc.near && !strip.jump; NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }
                    Behavior on width { enabled: win.settled && sc.near && !strip.jump; NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }
                    Behavior on rotation { enabled: win.settled && sc.near && !strip.jump; NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }
                    Behavior on opacity { enabled: win.settled; NumberAnimation { duration: 300 } }

                    RectangularShadow {
                        anchors.fill: parent
                        radius: 18
                        blur: sc.isCurrent ? 48 : 24
                        offset.y: sc.isCurrent ? 18 : 8
                        color: "#99000000"
                    }
                    RoundedImage {
                        anchors.fill: parent
                        radius: sc.isCurrent ? 20 : 14
                        src: sc.near && strip.visible ? sc.modelData.cover : ""
                        decodeWidth: 1280
                        loadAsync: !(strip.syncImages && sc.isCurrent) || win.settled
                        border: sc.isCurrent ? "#e6ffffff" : "#26ffffff"
                        parallax: (sc.x + sc.width / 2 - strip.centerX) / (strip.width / 2)
                    }
                    Rectangle {
                        visible: !!sc.modelData.badge && sc.isCurrent
                        anchors { top: parent.top; right: parent.right; margins: 14 }
                        radius: height / 2
                        height: 26
                        width: stripBadge.implicitWidth + 22
                        color: "#99000000"
                        Text {
                            id: stripBadge
                            anchors.centerIn: parent
                            text: sc.modelData.badge || ""
                            color: "#ffffff"
                            font.pixelSize: 13
                        }
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: 14
                        color: "#000000"
                        opacity: strip.shade(sc.k)
                        Behavior on opacity { NumberAnimation { duration: 320 } }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: sc.isCurrent ? strip.activated() : (strip.currentIndex = sc.modelIndex)
                    }
                }
            }
        }
    }

    component CoverFlow: PathView {
        id: view
        property bool shown: true
        property bool syncImages: false
        property real cy: height * 0.5
        // Driven by albumSwap (one-screen album change).
        property real swapFade: 1
        property real swapShift: 0
        signal activated()

        anchors.fill: parent
        visible: opacity > 0
        opacity: (shown ? 1 : 0) * swapFade
        scale: shown ? 1 : 0.92
        enabled: shown
        transform: Translate { y: view.swapShift }
        Behavior on opacity { enabled: win.settled && !albumSwap.running; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
        Behavior on scale { enabled: win.settled; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }

        pathItemCount: 7
        // Keep a few off-path cards alive so moving does not rebuild a card (and decode its image) each step.
        // Built after the first frame, when nothing is moving, so they do not delay the opening.
        cacheItemCount: win.settled ? 6 : 0
        preferredHighlightBegin: 0.5
        preferredHighlightEnd: 0.5
        highlightRangeMode: PathView.StrictlyEnforceRange
        highlightMoveDuration: win.settled ? 320 : 0
        path: flowPath

        Path {
            id: flowPath
            startX: -view.width * 0.08; startY: view.cy
            PathAttribute { name: "itemScale"; value: 0.42 }
            PathAttribute { name: "itemAngle"; value: 58 }
            PathAttribute { name: "itemZ"; value: 0 }
            PathAttribute { name: "itemFade"; value: 0.0 }
            PathLine { x: view.width * 0.31; y: view.cy }
            PathPercent { value: 0.357 }
            PathAttribute { name: "itemScale"; value: 0.7 }
            PathAttribute { name: "itemAngle"; value: 42 }
            PathAttribute { name: "itemZ"; value: 50 }
            PathAttribute { name: "itemFade"; value: 0.85 }
            PathLine { x: view.width * 0.5; y: view.cy }
            PathPercent { value: 0.5 }
            PathAttribute { name: "itemScale"; value: 1.0 }
            PathAttribute { name: "itemAngle"; value: 0 }
            PathAttribute { name: "itemZ"; value: 100 }
            PathAttribute { name: "itemFade"; value: 1.0 }
            PathLine { x: view.width * 0.69; y: view.cy }
            PathPercent { value: 0.643 }
            PathAttribute { name: "itemScale"; value: 0.7 }
            PathAttribute { name: "itemAngle"; value: -42 }
            PathAttribute { name: "itemZ"; value: 50 }
            PathAttribute { name: "itemFade"; value: 0.85 }
            PathLine { x: view.width * 1.08; y: view.cy }
            PathPercent { value: 1.0 }
            PathAttribute { name: "itemScale"; value: 0.42 }
            PathAttribute { name: "itemAngle"; value: -58 }
            PathAttribute { name: "itemZ"; value: 0 }
            PathAttribute { name: "itemFade"; value: 0.0 }
        }


        CardWheel {}

        delegate: Item {
            id: card
            required property var modelData
            required property int index
            readonly property bool isCurrent: PathView.isCurrentItem
            width: win.cardW
            height: win.cardH
            scale: PathView.itemScale ?? 0.42
            z: PathView.itemZ ?? 0
            opacity: PathView.itemFade ?? 0
            transform: Rotation {
                origin.x: card.width / 2
                origin.y: card.height / 2
                axis { x: 0; y: 1; z: 0 }
                angle: card.PathView.itemAngle ?? 0
            }

            RectangularShadow {
                anchors.fill: parent
                radius: 20
                blur: 48
                offset.y: 18
                color: "#99000000"
            }
            RoundedImage {
                anchors.fill: parent
                src: view.visible ? card.modelData.cover : ""  // hidden views hold no images
                // Only the focused card decodes before the first frame (~10 ms each); the rest right after.
                loadAsync: !(view.syncImages && card.index === view.currentIndex) || win.settled
                parallax: (card.x + card.width / 2 - view.width / 2) / (view.width / 2)
                border: card.isCurrent ? "#e6ffffff" : "#26ffffff"
            }
            Rectangle {
                anchors.fill: parent
                radius: 20
                color: "#000000"
                opacity: card.isCurrent ? 0 : 0.25
                Behavior on opacity { NumberAnimation { duration: 200 } }
            }
            Rectangle {
                visible: !!card.modelData.badge
                anchors { top: parent.top; right: parent.right; margins: 14 }
                radius: height / 2
                height: 26
                width: badgeText.implicitWidth + 22
                color: "#99000000"
                Text {
                    id: badgeText
                    anchors.centerIn: parent
                    text: card.modelData.badge || ""
                    color: "#ffffff"
                    font.pixelSize: 13
                    font.letterSpacing: 0.5
                }
            }

            MouseArea {
                anchors.fill: parent
                onClicked: card.isCurrent ? view.activated() : (view.currentIndex = card.index)
            }
        }
    }
}
