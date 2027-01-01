import QtQuick
import Clipsapp 1.0

Item {
    id: notes
    objectName: "bookmarks"
    readonly property real side: Math.max(443,Math.min(592,(width-71)*.347))
    readonly property real px: width-side-41
    readonly property real duration: Math.max(1,deck.duration)
    readonly property var entries: deck.marks
    readonly property int index: {
        const pos=deck.position
        let l=0,r=entries.length
        while (l<r) {
            let m=(l+r)>>1
            if (entries[m].time<=pos+4) l=m+1
            else r=m
        }
        return l-1
    }
    readonly property var current: index>=0?entries[index]:null
    readonly property bool near: !!current && Math.abs(current.time-deck.position)<(deck.playing?1800:60)
    function choose(entry) { ui.selectMark(entry.time) }
    function fit() {
        if (video.width>0 && video.height>0 && visible && !ui.fullscreen)
            deck.fit(Math.ceil(video.width*ui.scale*Screen.devicePixelRatio),Math.ceil(video.height*ui.scale*Screen.devicePixelRatio))
    }
    Component.onCompleted: {
        fit()
        if (deck.ready) deck.viewRange(0,deck.duration)
        enter.start()
    }
    ParallelAnimation {
        id: enter
        NumberAnimation { target: notes; property: "opacity"; from: ink.animate?.45:1; to: 1; duration: ink.ms(185) }
        NumberAnimation { target: notes; property: "y"; from: ink.travel(14); to: 0; duration: ink.ms(300); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
    }
    Timer { id: resized; interval: 120; onTriggered: notes.fit() }
    onWidthChanged: resized.restart()
    onHeightChanged: resized.restart()
    onVisibleChanged: if (visible) fit()
    Btn { x: 31; cy: 61; icon: "back"; tip: ink.tip(qsTr("Retour au montage"),"editclip",qsTr("Échap")); onClicked: ed.stepBack() }
    Txt { id: title; x: 95; cy: 59; px: 34; weight: 700; width: Math.min(implicitWidth,parent.width-721); text: ed.source.name||qsTr("Signets") }
    Badge { x: 133+title.width; cy: 60; tone: ink.sub; color: ink.pan; text: ink.clock(deck.duration,false) }
    Btn { x: parent.width-488; cy: 60; width: 180; text: qsTr("Partager"); icon: "share"; available: ed.available; onClicked: ed.send(true) }
    Btn { x: parent.width-289; cy: 60; width: 248; text: qsTr("Exporter en local"); icon: "save"; variant: 1; available: ed.available; onClicked: ed.send(false) }
    FilmSurface {
        id: video
        media: ed.media; x: 31; y: 118; width: notes.px-54; height: strip.y-y-26; radius: 15
        Hit {
            tip: ink.tip(deck.playing?"Pause":qsTr("Lire le clip"),"play",qsTr("Espace"))
            onPressed: deck.prepareResume()
            onClicked: deck.toggle(false)
            onDoubleClicked: ui.viewMedia(false)
        }
        Rectangle {
            anchors.fill: parent; radius: 15
            gradient: Gradient {
                GradientStop { position: 0; color: "#74050512" }
                GradientStop { position: .2; color: "#0007070a" }
                GradientStop { position: .68; color: "#0007070a" }
                GradientStop { position: 1; color: "#ed040511" }
            }
        }
        Badge { x: 24; cy: 34; color: "#b8080811"; tone: "white"; text: (ed.source.game||qsTr("Bibliothèque"))+"   ·   "+ed.source.height+"p   ·   "+ed.source.fps+qsTr(" i/s") }
        Item {
            width: parent.width; height: 40; y: parent.height-117
            opacity: notes.near?1:0; visible: opacity>0
            Behavior on opacity { NumberAnimation { duration: ink.ms(130) } }
            Glyph { cx: 40; cy: 20; d: 19; name: "flag"; tone: ink.accent }
            Txt { x: 62; cy: 20; px: 20; weight: 600; width: parent.width-90; tone: "white"; text: notes.current?.label||qsTr("Sans titre") }
        }
        Btn {
            x: 25; cy: parent.height-46; width: 40; height: 40; radius: 20; variant: 3; tone: "#0a1119"; base: "white"; icon: deck.playing?"pause":"play"
            onHoveredChanged: if (hovered) ui.nearPlay()
            onDownChanged: if (down) deck.prepareResume()
            onClicked: deck.toggle()
        }
        Txt { x: 84; cy: parent.height-46; mono: true; px: 16; tone: "white"; weight: 600; text: ink.clock(deck.position,false)+" / "+ink.clock(deck.duration,false) }
        Btn { x: parent.width-216; cy: parent.height-46; variant: 3; tone: "white"; icon: deck.volume?"speaker":"muted"; onClicked: ed.quiet() }
        SliderBar { x: parent.width-171; cy: parent.height-46; width: 129; tone: "white"; track: "#73ffffff"; value: deck.volume; tip: qsTr("Écoute   ")+deck.volume+qsTr(" %"); onMoved: n=>deck.volume=n }
    }
    Panel {
        x: notes.px; y: 118; width: notes.side; height: video.height
        Glyph { cx: 34; cy: 39; d: 22; tone: ink.accent; name: "flag" }
        Txt { x: 60; cy: 39; px: 23; weight: 700; text: qsTr("Signets") }
        Badge { x: 158; cy: 40; text: notes.entries.length }
        Btn { x: parent.width-194; cy: 39; width: 171; icon: "plus"; variant: 1; text: qsTr("Ajouter ici"); available: deck.ready; onClicked: ed.pin(); tip: ink.tip(qsTr("Ajouter un signet"),"flag","B") }
        Hairline { x: 20; y: 79; width: parent.width-40 }
        ListView {
            id: marks
            x: 14; y: 90; width: parent.width-28; height: parent.height-y-65
            model: notes.entries; clip: true; boundsBehavior: Flickable.StopAtBounds
            currentIndex: notes.index
            highlightRangeMode: ListView.ApplyRange
            highlightMoveDuration: ink.ms(215)
            delegate: Item {
                id: row
                required property int index
                required property var modelData
                readonly property bool chosen: notes.index===index
                width: marks.width; height: 72
                Rectangle {
                    y: 5; width: parent.width; height: 62; radius: 11
                    color: row.chosen?ink.tint:mark.hover?ink.pan:"transparent"
                    Behavior on color { ColorAnimation { duration: ink.ms(152) } }
                }
                Txt { x: 18; cy: 36; text: ink.clock(row.modelData.time,false); mono: true; px: 15; weight: 600; tone: row.chosen?ink.accent:ink.sub }
                Txt { id: line; x: 95; cy: 36; width: parent.width-206; text: row.modelData.label||qsTr("Sans titre"); px: 16; weight: 600 }
                Item { width: parent.width-102; height: 72
                    Hit { id: mark; tip: line.truncated?line.text:qsTr("Aller au signet"); onClicked: notes.choose(row.modelData); onDoubleClicked: notes.choose(row.modelData) }
                }
                Btn { x: parent.width-99; cy: 36; icon: "edit"; variant: row.chosen?0:3; tone: row.chosen?ink.accent:ink.muted; tip: qsTr("Renommer le signet"); onClicked: ed.pin(row.modelData) }
                Btn { x: parent.width-49; cy: 36; icon: "x"; variant: 3; glyphSize: 15; tip: qsTr("Retirer le signet"); onClicked: deck.removeMark(row.modelData.time) }
            }
        }
        ScrollThumb { view: marks }
        Txt { x: 26; cy: 133; tone: ink.sub; text: qsTr("Placez la tête de lecture puis appuyez sur B."); visible: !notes.entries.length }
        Txt { x: 26; cy: parent.height-30; px: 14; tone: ink.muted; text: qsTr("Le nom reste facultatif. Modifiez-le après la partie.") }
    }
    Panel {
        id: strip
        x: 31; width: parent.width-72; height: 228; y: parent.height-height-41
        Txt { x: 27; cy: 38; small: true; text: qsTr("Montage", "workspace") }
        Txt { x: 146; cy: 37; weight: 600; tone: ink.sub; text: qsTr("Clip entier") }
        Txt { x: 244; cy: 38; mono: true; tone: ink.accent; text: ink.clock(deck.duration,false); px: 14; weight: 600 }
        Txt { x: parent.width-width-30; cy: 38; text: qsTr("Cliquez dans la piste pour choisir un instant."); tone: ink.muted; px: 14 }
        Item {
            id: track
            x: 36; width: parent.width-74; height: strip.height
            Repeater {
                model: 11
                Item {
                    required property int index
                    x: track.width*index/10
                    Txt { x: parent.index===0?0:parent.index===10?-width:-width/2; cy: 81; text: notes.duration<10000?ed.tc(parent.index*notes.duration/10):ink.clock(parent.index*notes.duration/10,false); mono: true; px: 13; tone: ink.muted }
                }
            }
            Rectangle { y: 123; width: track.width; height: 43; radius: 6; color: ink.pan }
            ReelLayer { player: deck; y: 123; width: track.width; height: 43; span: notes.duration }
            Rectangle { y: 172; width: track.width; height: 25; radius: 6; color: ink.mix(ink.bg,ink.live,.1) }
            ReelLayer { player: deck; stream: ed.audio[0]?.stream??0; visible: !!ed.n; x: 5; y: 173; width: track.width-10; height: 23; span: notes.duration; tint: ink.live }
            Rectangle { x: track.width*deck.position/notes.duration-1; y: 107; width: 2; height: 95; color: "white" }
            MouseArea {
                y: 98; width: parent.width; height: 108; cursorShape: Qt.PointingHandCursor
                function locate(px) { ed.jump(Math.round(Math.min(1,Math.max(0,px/width))*notes.duration)) }
                onPressed: mouse=>locate(mouse.x)
                onPositionChanged: mouse=>{ if (pressed) locate(mouse.x) }
            }
            Repeater {
                model: notes.entries
                Item {
                    required property int index
                    required property var modelData
                    x: track.width*modelData.time/notes.duration-11; y: 93; width: 22; height: 29
                    Glyph { anchors.centerIn: parent; d: 19; name: "flag"; tone: parent.index===notes.index?ink.accent:ink.sub }
                    Hit { tip: ink.tip(parent.modelData.label||qsTr("Sans titre"),"flag",ed.tc(parent.modelData.time)); onClicked: notes.choose(parent.modelData); onDoubleClicked: notes.choose(parent.modelData) }
                }
            }
        }
    }
}
