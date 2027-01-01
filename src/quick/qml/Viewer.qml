import QtQuick

FocusScope {
    id: viewer
    objectName: "viewer"
    property bool photos: ui.viewingPhotos
    readonly property var shelf: photos?shots:clips
    readonly property var media: shelf.single
    readonly property var info: media?media.details:({})
    readonly property int index: media?shelf.position(media.path):-1
    property int priorVolume: 75
    property bool controls: true
    readonly property bool canBrowse: ui.page!==3 && shelf.count>1
    focus: true
    function jump(i) {
        if (!canBrowse || i<0 || i>=shelf.count || i===index) return
        const playing=deck.playing
        shelf.select(shelf.at(i).path)
        if (!photos && playing) deck.toggle(false)
        wake()
    }
    function togglePlayback() {
        // A seek outside the trim shows the source. Resume that position too.
        const inRange=deck.omit || (deck.position>=deck.begin && deck.position<deck.end)
        deck.toggle(deck.preview || (ui.page===3 && inRange))
    }
    function wake() { controls=true; hideTimer.restart() }
    function mute() {
        if (deck.volume>0) { priorVolume=deck.volume; deck.volume=0 }
        else deck.volume=priorVolume
    }
    function exitViewer() { ui.exitMedia() }
    function editImage() { ui.exitMedia(); ui.go(4) }
    function fit() {
        if (!photos && width>0 && height>0) deck.fit(Math.round(studio.width*Screen.devicePixelRatio),Math.round(studio.height*Screen.devicePixelRatio))
    }
    onWidthChanged: fitLater.restart()
    onHeightChanged: fitLater.restart()
    Component.onCompleted: {
        forceActiveFocus()
        wake()
        fit()
        if (!photos && !deck.playing) deck.toggle(ui.page===3)
    }
    Timer { id: fitLater; interval: 110; onTriggered: viewer.fit() }
    Timer {
        id: hideTimer; interval: 2250
        onTriggered: {
            if (viewer.photos || !deck.playing) return
            if (sound.expanded || volume.down || bar.down) restart()
            else viewer.controls=false
        }
    }
    Connections {
        target: deck
        function onStatusChanged() { if (viewer.visible && !viewer.photos) viewer.wake() }
    }
    Rectangle { anchors.fill: parent; color: viewer.photos?"#050507":"#07070a" }
    FilmSurface { visible: !viewer.photos; anchors.fill: parent; radius: 0; media: visible?viewer.media:null }
    Image {
        visible: viewer.photos; anchors.fill: parent
        source: visible && viewer.media?viewer.info.imageUrl||"":""
        asynchronous: true; fillMode: Image.PreserveAspectFit; autoTransform: true; cache: false
    }
    MouseArea {
        anchors.fill: parent; hoverEnabled: true
        cursorShape: viewer.controls?Qt.ArrowCursor:Qt.BlankCursor
        onPositionChanged: viewer.wake()
        onPressed: if (!viewer.photos && ui.page!==3) deck.prepareResume()
        onClicked: if (!viewer.photos) { viewer.wake(); viewer.togglePlayback() }
        onDoubleClicked: viewer.exitViewer()
        onWheel: wheel=>{ viewer.wake(); if (viewer.photos) viewer.jump(viewer.index+(wheel.angleDelta.y>0?-1:1)); else deck.volume+=wheel.angleDelta.y>0?5:-5 }
    }
    Item {
        anchors.fill: parent; opacity: viewer.controls?1:0; enabled: viewer.controls
        Behavior on opacity { NumberAnimation { duration: ink.ms(180) } }
        Rectangle {
            width: parent.width; height: viewer.photos?90:parent.height*.21
            color: "#ad000000"
            gradient: viewer.photos?null:shade
            Gradient { id: shade; GradientStop { position: 0; color: "#dd000000" } GradientStop { position: 1; color: "#00000000" } }
            Btn { x: 27; cy: 60; icon: "back"; glyphSize: 24; tone: "white"; visible: !viewer.photos; variant: 3; tip: qsTr("Retour"); onClicked: viewer.exitViewer() }
            Txt { x: viewer.photos?55:89; cy: viewer.photos?43:60; px: 23; weight: 700; width: parent.width-x-108; text: viewer.info.name||""; tone: "white" }
            Btn { x: parent.width-(viewer.photos?75:79); cy: viewer.photos?42:58; icon: "x"; glyphSize: viewer.photos?26:24
                  tone: "white"; variant: 3; tip: ink.tip(qsTr("Fermer"),"",qsTr("Échap")); onClicked: viewer.exitViewer() }
        }
        Repeater {
            model: viewer.canBrowse?2:0
            Item {
                id: side
                required property int index
                x: index?parent.width-width:0; y: parent.height*.494-92
                width: 90; height: 184
                HoverHandler { id: nearEdge }
                Btn {
                    x: side.index?side.width-39-width/2:39-width/2; cy: 92
                    icon: side.index?"chevright":"chevleft"; glyphSize: 28
                    height: 43; variant: 3; base: ink.pan; tone: "white"
                    available: side.index?viewer.index<viewer.shelf.count-1:viewer.index>0
                    opacity: viewer.photos || nearEdge.hovered || hovered || (ui.tabFocus && activeFocus) ? available?1:.47 : 0
                    Behavior on opacity { NumberAnimation { duration: ink.ms(147) } }
                    tip: side.index?qsTr("Suivant"):qsTr("Précédent")
                    onClicked: viewer.jump(viewer.index+(side.index?1:-1))
                }
            }
        }
        Rectangle {
            id: transport
            visible: !viewer.photos
            width: parent.width; height: parent.height*.32; y: parent.height-height
            readonly property real row: height-115
            gradient: Gradient { GradientStop { position: 0; color: "#00000000" } GradientStop { position: 1; color: "#ef000000" } }
            Btn { x: 54; cy: transport.row; width: 56; height: 56; radius: 28; icon: deck.playing?"pause":"play"; variant: 1; glyphSize: 25
                  onHoveredChanged: if (hovered && !viewer.photos && ui.page!==3) ui.nearPlay()
            onDownChanged: if (down && !viewer.photos && ui.page!==3) deck.prepareResume()
            tip: ink.tip(qsTr("Lecture / Pause"),"",qsTr("Espace")); onClicked: { viewer.wake(); viewer.togglePlayback() } }
            Btn { x: 139; cy: transport.row; icon: "start"; tone: "white"; variant: 3; tip: qsTr("Image précédente"); onClicked: deck.step(-1) }
            Btn { x: 201; cy: transport.row; icon: "end"; tone: "white"; variant: 3; tip: qsTr("Image suivante"); onClicked: deck.step(1) }
            SliderBar { id: bar; x: 271.5; cy: transport.row; width: counter.x-x-35.5; tone: ink.accent; track: "#55ffffff"; weight: 4
                        value: deck.position; high: deck.duration; onMoved: t=>{ viewer.wake(); deck.seek(t) }
                        onReleased: { deck.finishSeek(); viewer.wake() } }
            Txt { id: counter; x: parent.width-422; cy: transport.row; text: ink.clock(deck.position,false)+" / "+ink.clock(deck.duration,false)
                  tone: "white"; mono: true; px: deck.duration>=3600000?16:18; weight: 600 }
            Item {
                id: sound
                property bool expanded: false
                x: parent.width-285; y: transport.row-81; width: 168; height: 105
                HoverHandler {
                    id: nearVolume
                    enabled: sound.expanded
                    onHoveredChanged: if (hovered) fold.stop(); else fold.restart()
                }
                Timer { id: fold; interval: 175; onTriggered: if (!volume.down && !speaker.hovered && !nearVolume.hovered) sound.expanded=false }
                Btn {
                    id: speaker; objectName: "viewerSpeaker"
                    x: 64; cy: 81; icon: deck.volume?"speaker":"muted"; tone: "white"; variant: 3
                    tip: sound.expanded?"":ink.tip(qsTr("Couper ou rétablir l’écoute"),"","M")
                    onHoveredChanged: {
                        if (hovered) { viewer.wake(); sound.expanded=true }
                        else fold.restart()
                    }
                    onClicked: viewer.mute()
                }
                Rectangle {
                    objectName: "viewerVolume"
                    width: parent.width; y: sound.expanded?0:ink.travel(6); height: 50; color: ink.pan; border.color: ink.border; radius: ink.radius
                    opacity: sound.expanded?1:0; enabled: sound.expanded
                    Behavior on y { NumberAnimation { duration: ink.ms(185); easing.type: Easing.OutCubic } }
                    Behavior on opacity { NumberAnimation { duration: ink.ms(125) } }
                    MouseArea { anchors.fill: parent }
                    SliderBar { id: volume; objectName: "viewerLevel"; x: 10; cy: 25; width: 98; value: deck.volume; onMoved: v=>deck.volume=v; onReleased: fold.restart() }
                    Txt { x: 114; width: 49; cy: 25; text: deck.volume+qsTr(" %"); px: 13; mono: true; weight: 600; tone: ink.accent }
                }
            }
            Btn { x: parent.width-155; cy: transport.row; icon: "camera"; tone: "white"; variant: 3; tip: qsTr("Capturer cette image"); onClicked: studio.still() }
            Btn { x: parent.width-93; cy: transport.row; icon: "shrink"; tone: "white"; variant: 3; tip: qsTr("Quitter le plein écran"); onClicked: viewer.exitViewer() }
            Txt { x: 55; cy: parent.height-40; tone: "#d8ffffff"; text: viewer.media?viewer.info.game+"   ·   "+viewer.info.height+"p   ·   "+viewer.info.fps+qsTr(" i/s"):"" }
            Txt { x: parent.width-width-59; cy: parent.height-41; tone: "#d8ffffff"; px: 14; weight: 500; text: qsTr("Espace   Lecture     /     ←  →   Parcourir     /     Échap   Fermer") }
        }
        Item {
            visible: viewer.photos; y: parent.height-102; width: parent.width; height: 102
            Btn { x: parent.width/2-135; cy: 51; width: 125; icon: "copy"; text: qsTr("Copier"); onClicked: studio.copy(viewer.shelf.selection,true) }
            Btn { x: parent.width/2+8; cy: 51; width: 148; icon: "edit"; variant: 1; text: qsTr("Annoter"); onClicked: viewer.editImage() }
        }
    }
    Keys.onPressed: event=>{
        wake()
        const key=event.key
        event.accepted=true
        if (key===Qt.Key_Escape || key===Qt.Key_F || key===Qt.Key_F11) exitViewer()
        else if (key===Qt.Key_Space || key===Qt.Key_K) {
            if (event.isAutoRepeat) return
            if (photos) exitViewer()
            else viewer.togglePlayback()
        }
        else if (key===Qt.Key_Left) photos?jump(index-1):deck.seek(deck.position-5000)
        else if (key===Qt.Key_Right) photos?jump(index+1):deck.seek(deck.position+5000)
        else if (key===Qt.Key_M && !photos) mute()
        else if (key===Qt.Key_Home) photos?jump(0):deck.seek(0)
        else if (key===Qt.Key_End) photos?jump(shelf.count-1):deck.seek(deck.duration-1)
        else if (key===Qt.Key_PageUp || key===Qt.Key_Up) jump(index-1)
        else if (key===Qt.Key_PageDown || key===Qt.Key_Down) jump(index+1)
        else if ((key===Qt.Key_Return || key===Qt.Key_Enter) && photos) editImage()
        else if (key===Qt.Key_C && event.modifiers&Qt.ControlModifier) studio.copy(shelf.selection,photos)
        else event.accepted=false
    }
}
