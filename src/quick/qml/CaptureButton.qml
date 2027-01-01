import QtQuick

Item {
    id: control
    required property bool replay
    property var stateData: studio.capture
    property bool running: replay ? stateData.active : stateData.recording
    property bool ready: false
    property bool saved: false
    readonly property color live: replay ? ink.live : ink.red
    readonly property bool hover: activate.hover
    readonly property color borderTone: hover ? ink.mix(ink.bg,live,.62) : running ? ink.mix(ink.bg,live,.38) : ink.mix(ink.bg,ink.text,.24)
    width: replay?211:208
    height: 54
    objectName: replay?"replay":"record"
    onRunningChanged: {
        if (!running && saved) { restore.stop(); saved=false }
        if (ready && ink.travel(1) && studio.visible) { trace.restart(); flick.restart() }
    }
    NumberAnimation { id: flick; target: control; property: "scale"; from: .957; to: 1; duration: 260; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
    Component.onCompleted: ready=true
    Rectangle {
        anchors.fill: parent
        radius: 14
        border.width: 1
        border.color: control.borderTone
        Behavior on border.color { ColorAnimation { duration: ink.ms(185) } }
        gradient: Gradient {
            GradientStop { position: 0; color: ink.mix(ink.bg,control.running ? control.live : ink.text,control.running?.089:.061) }
            GradientStop { position: 1; color: ink.mix(ink.bg,control.running ? control.live : ink.text,control.running?.036:.027) }
        }
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: control.running?control.live:ink.text
            opacity: activate.pressed ? .09 : activate.hover ? .028 : 0
            Behavior on opacity { NumberAnimation { duration: ink.ms(125) } }
        }
    }
    // Only painted during a state change. Follow the actual rounded outline,
    // from the middle of the top edge towards the save area, then back to the starting point.
    Canvas {
        id: stroke
        anchors.fill: parent
        visible: trace.running
        property real progress: 0
        onProgressChanged: requestPaint()
        onPaint: {
            const c=getContext("2d"), x=1, y=1, w=width-2, h=height-2, r=13, l=w-2*r, s=h-2*r, a=Math.PI*r/2
            let remaining=(2*l+2*s+4*a)*progress
            c.clearRect(0,0,width,height)
            c.beginPath()
            c.moveTo(x+w/2,y)
            function line(left,top,dx,dy,len) {
                if (remaining>0) c.lineTo(left+dx*Math.min(len,remaining),top+dy*Math.min(len,remaining))
                remaining-=len
            }
            function corner(left,top,start) {
                if (remaining>0) c.arc(left,top,r,start,start+Math.min(a,remaining)/r,false)
                remaining-=a
            }
            line(x+w/2,y,1,0,l/2); corner(x+w-r,y+r,-Math.PI/2)
            line(x+w,y+r,0,1,s); corner(x+w-r,y+h-r,0)
            line(x+w-r,y+h,-1,0,l); corner(x+r,y+h-r,Math.PI/2)
            line(x,y+h-r,0,-1,s); corner(x+r,y+r,Math.PI)
            line(x+r,y,1,0,l/2)
            const color=control.running?control.live:ink.sub
            c.lineCap="round"
            c.lineWidth=5.5; c.strokeStyle=ink.alpha(color,.24); c.stroke()
            c.lineWidth=1.75; c.strokeStyle=color; c.stroke()
        }
        ParallelAnimation {
            id: trace
            NumberAnimation { target: stroke; property: "progress"; from: 0; to: 1; duration: 810; easing.type: Easing.BezierSpline; easing.bezierCurve: [.38,.09,.19,1,1,1] }
            SequentialAnimation {
                NumberAnimation { target: stroke; property: "opacity"; from: .52; to: 1; duration: 180 }
                PauseAnimation { duration: 527 }
                NumberAnimation { target: stroke; property: "opacity"; to: 0; duration: 248 }
            }
        }
        PathInterpolator {
            id: cursor
            progress: stroke.progress
            path: Path {
                startX: stroke.width/2; startY: 1
                PathLine { x: stroke.width-14; y: 1 }
                PathArc { x: stroke.width-1; y: 14; radiusX: 13; radiusY: 13 }
                PathLine { x: stroke.width-1; y: stroke.height-14 }
                PathArc { x: stroke.width-14; y: stroke.height-1; radiusX: 13; radiusY: 13 }
                PathLine { x: 14; y: stroke.height-1 }
                PathArc { x: 1; y: stroke.height-14; radiusX: 13; radiusY: 13 }
                PathLine { x: 1; y: 14 }
                PathArc { x: 14; y: 1; radiusX: 13; radiusY: 13 }
                PathLine { x: stroke.width/2; y: 1 }
            }
        }
        Rectangle {
            x: cursor.x-5; y: cursor.y-1.25; rotation: cursor.angle
            radius: 1.25; width: 10; height: 2.5; color: "#f4ffff"
            opacity: Math.min(1,stroke.progress*11)*(1-stroke.progress*.8)
        }
    }
    Rectangle {
        x: control.replay?12.5:15; y: control.replay?12.5:18
        width: control.replay?9:18; height: width; radius: width/2
        color: control.running?control.live:control.replay?ink.quiet:"transparent"
        border.width: control.replay?0:1.75; border.color: control.running?control.live:ink.muted
        scale: activate.pressed?.8:1
        Behavior on scale { NumberAnimation { duration: ink.ms(180); easing.type: Easing.OutBack } }
        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 1.5; visible: !control.replay && control.running; color: ink.bg }
    }
    Txt {
        x: control.replay?29:45; cy: 16
        weight: 600
        text: !control.replay?qsTr("Enregistrement"):control.running?(control.stateData.starting?qsTr("Démarrage…"):qsTr("Replay actif")):qsTr("Replay arrêté")
        tone: control.running?control.live:control.replay?ink.sub:ink.text
    }
    Txt {
        x: control.replay?14:45; cy: control.replay?39:38
        mono: control.replay; px: control.replay?13:14; weight: 600
        text: control.replay?control.stateData.elapsed+" / "+control.stateData.capacity:control.running?qsTr("Actif   ·   ")+control.stateData.recordClock:qsTr("Arrêté")
        tone: control.replay?ink.sub:control.running?control.live:ink.muted
    }
    Item {
        width: control.replay?160:parent.width; height: parent.height
        Hit {
            id: activate
            tip: control.replay ? ink.tip(control.running?qsTr("Arrêter le replay"):qsTr("Activer le replay"),"","",control.stateData.warning ||
                                      (control.running?qsTr("Les clips déjà sauvegardés restent dans votre bibliothèque."):qsTr("Gardez les derniers instants de jeu en mémoire."))) :
                 ink.captureTip(1,control.running?qsTr("Arrêter et sauvegarder"):qsTr("Lancer l’enregistrement"),"",control.stateData.recordKey,control.running?qsTr("L’enregistrement sera conservé sur ce PC."):qsTr("Cliquez de nouveau pour arrêter et sauvegarder la vidéo."))
            onClicked: control.replay ? studio.toggleReplay() : studio.toggleRecording()
        }
    }
    Hairline { visible: control.replay; x: 160; y: 12; height: 30; color: ink.mix(ink.bg,ink.text,.17) }
    Item {
        visible: control.replay
        x: 161; y: 1; width: 49; height: 52
        Glyph {
            id: download
            visible: !control.saved
            name: control.stateData.saving?"clock":"save"
            anchors.centerIn: parent
            d: 21
            tone: !control.running || (!save.keyboard && !control.stateData.saving)?ink.quiet:save.hover?ink.mix(ink.accent,ink.text,.29):ink.accent
            scale: save.pressed && save.keyboard?.89:save.hover && save.keyboard?1+ink.travel(.12):1
            Behavior on scale { NumberAnimation { duration: ink.ms(140); easing.type: Easing.OutCubic } }
        }
        // Draw the two strokes progressively, using only two small scene graph primitives.
        Item {
            id: check
            objectName: "savedCheck"
            visible: control.saved
            anchors.centerIn: parent
            width: 24; height: 24
            property real progress: 1
            readonly property real length: progress*21.94
            Item {
                x: 5; y: 12.5; rotation: 45
                Rectangle {
                    visible: check.progress>0
                    x: -1.12; y: -1.12; radius: 1.12; height: 2.24
                    width: Math.min(check.length,7.07)+2.24
                    color: control.live; antialiasing: true
                }
            }
            Item {
                x: 10; y: 17.5; rotation: -47.73
                Rectangle {
                    visible: check.length>7.07
                    x: -1.12; y: -1.12; radius: 1.12; height: 2.24
                    width: Math.max(0,check.length-7.07)+2.24
                    color: control.live; antialiasing: true
                }
            }
            ParallelAnimation {
                id: tick
                NumberAnimation { target: check; property: "progress"; from: 0; to: 1; duration: 330; easing.type: Easing.BezierSpline; easing.bezierCurve: [0,0,.58,1,1,1] }
                NumberAnimation { target: check; property: "scale"; from: .76; to: 1; duration: 245; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            }
        }
        Hit {
            id: save
            objectName: "save-clip"
            keyboard: !!control.stateData.canSave
            cursorShape: keyboard?Qt.PointingHandCursor:Qt.ArrowCursor
            tip: control.running ? ink.captureTip(0,control.stateData.saving?qsTr("Sauvegarde en cours"):keyboard?qsTr("Sauvegarder le clip"):qsTr("Remplissage du tampon…"),"",control.stateData.replayKey) :
                                   ink.tip(qsTr("Sauvegarde indisponible"),"info","",qsTr("Activez le replay pour conserver les dernières secondes."))
            onClicked: if (keyboard) studio.saveReplay()
        }
        Connections {
            target: studio
            enabled: control.replay
            function onReplaySaved() {
                if (!control.running) return
                control.saved=true
                if (ink.travel(1) && studio.visible) tick.restart()
                else { tick.stop(); check.progress=1; check.scale=1 }
                restore.restart()
            }
        }
        Timer { id: restore; interval: 1140; onTriggered: control.saved=false }
    }
}
