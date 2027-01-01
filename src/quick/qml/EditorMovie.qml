import QtQuick

FilmSurface {
    id: movie
    media: ed.media
    radius: 16
    readonly property real screenRatio: ed.source.width/Math.max(1,ed.source.height)
    readonly property bool framing: ed.tab===2 && !deck.preview && deck.ready
    function fit() {
        if (width>0 && height>0 && visible && !ui.fullscreen) deck.fit(Math.ceil(width*ui.scale*Screen.devicePixelRatio),Math.ceil(height*ui.scale*Screen.devicePixelRatio))
    }
    Timer { id: resize; interval: 130; onTriggered: movie.fit() }
    onWidthChanged: resize.restart()
    onHeightChanged: resize.restart()
    onVisibleChanged: if (visible) fit()
    Component.onCompleted: fit()
    Hit {
        anchors.fill: parent
        enabled: !movie.framing
        onPressed: deck.prepareResume()
        tip: ink.tip(deck.playing?"Pause":qsTr("Lire le clip"),"play",qsTr("Espace"))
        onClicked: deck.toggle(false)
        onDoubleClicked: ui.viewMedia(false)
        onWheel: wheel=>{ deck.volume+=wheel.angleDelta.y>0?5:-5 }
    }
    Loader {
        active: movie.framing
        anchors.centerIn: parent
        width: Math.min(movie.width,movie.height*movie.screenRatio)
        height: Math.min(movie.height,movie.width/Math.max(.01,movie.screenRatio))
        sourceComponent: CropBox {
            sourceWidth: Math.max(1,ed.source.width)
            sourceHeight: Math.max(1,ed.source.height)
            ratio: ed.aspect<0?0:ed.aspects[ed.aspect]
            bounds: ed.crop
            onApplied: rect=>ed.adjust(rect)
        }
    }
    Rectangle {
        width: parent.width; height: 104
        topLeftRadius: movie.radius; topRightRadius: movie.radius
        gradient: Gradient { GradientStop { position: 0; color: "#8302040a" } GradientStop { position: 1; color: "#0002040a" } }
    }
    Badge {
        x: 17; cy: 32; color: "#c90c101c"; tone: "white"; text: deck.preview?qsTr("Résultat"):ed.kept?qsTr("Dans l’export"):qsTr("Hors export")
        Hit { tip: ink.tip(qsTr("Zone de montage"),"cut","",qsTr("Les passages assombris dans la frise sont exclus de l’export.")); onClicked: ed.tab=0 }
    }
    Btn { x: parent.width-103; cy: 33; icon: "camera"; tone: "white"; base: "#bb0b111b"; variant: 3; tip: qsTr("Capturer cette image en PNG"); available: deck.ready; onClicked: studio.still() }
    Btn { x: parent.width-55; cy: 33; icon: "expandcorner"; tone: "white"; base: "#bb0b111b"; variant: 3; tip: ink.tip(qsTr("Plein écran"),"expand","F"); onClicked: ui.viewMedia(false) }
    Rectangle {
        width: parent.width; height: 129; y: parent.height-height
        bottomLeftRadius: movie.radius; bottomRightRadius: movie.radius
        gradient: Gradient { GradientStop { position: 0; color: "#0005070a" } GradientStop { position: 1; color: "#ec05070a" } }
    }
    Item {
        x: 0; y: parent.height-60; width: parent.width; height: 48
        Btn { x: 11; cy: 24; icon: "start"; tone: "white"; variant: 3; tip: ink.tip(qsTr("Retour au début"),"start",qsTr("Début", "key")); onClicked: ed.jump(deck.omit?0:deck.begin) }
        Btn { x: 52; cy: 24; icon: "stepback"; glyphSize: 19; tone: "white"; variant: 3; tip: ink.tip(qsTr("Image précédente"),"prev","←"); onClicked: deck.step(-1) }
        Btn {
            x: 92; cy: 24; width: 42; height: 42; radius: 21; variant: 1; icon: deck.playing?"pause":"play"
            onHoveredChanged: if (hovered) ui.nearPlay()
            onDownChanged: if (down) deck.prepareResume()
            tip: ink.tip(deck.playing?"Pause":qsTr("Lire le clip"),"play",qsTr("Espace")); onClicked: deck.toggle(false)
        }
        Btn { x: 135; cy: 24; icon: "stepforward"; glyphSize: 19; tone: "white"; variant: 3; tip: ink.tip(qsTr("Image suivante"),"next","→"); onClicked: deck.step(1) }
        Txt { id: clock; objectName: "editorClock"; x: 198; cy: 24; px: 17; mono: true; text: ed.tc(deck.position); tone: "white"; weight: 650 }
        Txt { id: totalClock; x: clock.x+clock.width+10; cy: 24; px: 16; mono: true; text: "/ "+ed.tc(deck.duration); tone: "#d4d7df"; weight: 600 }
        MouseArea {
            x: clock.x; height: parent.height; width: totalClock.x+totalClock.width-x
            acceptedButtons: Qt.NoButton; hoverEnabled: true
            onEntered: ui.hint(this,ink.tip(qsTr("Temps et images"),"clock","Ctrl + T",
                qsTr("Après le point, le compteur indique l’image dans la seconde à %1 i/s. La coupe rapide accepte les millisecondes.").arg(ed.source.fps||60)))
            onExited: ui.unhint(this)
            onVisibleChanged: if (!visible) ui.unhint(this)
        }
        Btn { x: parent.width-280; cy: 24; icon: "pinnew"; glyphSize: 20; base: "#af11131e"; tone: "white"; variant: 3; tip: ink.tip(qsTr("Ajouter un signet"),"flag","B"); onClicked: ed.pin() }
        Btn { x: parent.width-223; cy: 24; icon: deck.volume?"speaker":"muted"; tone: "white"; variant: 3; onClicked: ed.quiet(); tip: deck.volume?qsTr("Couper le son de l’aperçu"):qsTr("Rétablir le son de l’aperçu") }
        SliderBar { x: parent.width-183; cy: 24; width: 105; tone: "white"; track: "#73ffffff"; value: deck.volume; tip: qsTr("Écoute   ")+deck.volume+qsTr(" %"); onMoved: n=>deck.volume=n }
        Btn {
            id: rate
            x: parent.width-72; cy: 24; width: 60; text: String(deck.speed).replace(".",i18n.english?".":",")+"×"; variant: 3; tone: "white"; tip: qsTr("Vitesse de lecture")
            onClicked: {
                const speeds=[.5,1,1.5,2]
                ui.menu(rate,speeds.map(v=>({text:String(v).replace(".",i18n.english?".":",")+"×",checked:v===deck.speed})),i=>deck.speed=speeds[i],149)
            }
        }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 74; height: 74; radius: 37; color: "#c4060b11"; opacity: 0
        Glyph { anchors.centerIn: parent; name: deck.playing?"play":"pause"; d: 28; tone: "white" }
        Connections { target: deck; function onStatusChanged() {
            if (deck.ready && movie.visible && ed.keys && ink.animate && pulseBox.started!==deck.playing) {
                pulseBox.started=deck.playing; pulse.restart()
            }
        } }
        property bool started: false
        ParallelAnimation {
            id: pulse
            SequentialAnimation {
                NumberAnimation { target: pulseBox; property: "opacity"; from: 0; to: 1; duration: ink.ms(65) }
                NumberAnimation { target: pulseBox; property: "opacity"; to: 0; duration: ink.ms(235); easing.type: Easing.InQuad }
            }
            NumberAnimation { target: pulseBox; property: "scale"; from: 1-ink.travel(.22); to: 1+ink.travel(.2); duration: ink.ms(300); easing.type: Easing.OutCubic }
        }
        id: pulseBox
    }
}
