import QtQuick

// No player is started on hover. Only pointer motion can queue another still.
Loader {
    id: skim
    anchors.fill: parent
    required property var pointerArea
    required property var info
    property real corner: 12
    property bool review: false
    readonly property real px: pointerArea.hover ? pointerArea.mouseX-(review?0:parent.x) : -1
    readonly property real py: pointerArea.hover ? pointerArea.mouseY-(review?0:parent.y) : -1
    active: visible && !!info?.duration && px>=0 && px<=width && py>=0 && py<=height &&
            !pointerArea.pressed && !deck.playing && !studio.filesBusy && !ui.fullscreen && !ui.modal && !ui.menuOpen && ui.page===0 &&
            studio.visible && studio.visibility!==Window.Minimized
    sourceComponent: Item {
        id: still
        objectName: "skim"
        property string path: skim.info.path||""
        property string frame: ""
        property double time: 0
        property bool warm: false
        property real fraction: Math.min(1,Math.max(0,skim.px/Math.max(1,width)))
        onFractionChanged: if (warm && !delay.running) delay.start()
        onPathChanged: {
            if (warm) { studio.endSkim(still); frame=""; warm=false; delay.restart() }
        }
        Component.onDestruction: studio.endSkim(still)
        Timer {
            id: delay
            interval: !still.warm?230:(studio.capture.recording||studio.capture.active?170:105)
            running: true
            repeat: false
            onTriggered: {
                still.warm=true
                studio.skim(still,still.path,still.fraction)
            }
        }
        Connections {
            target: studio
            function onSkimmed(owner,url,at) { if (owner===still) { still.frame=url; still.time=at } }
        }
        RoundedImage {
            anchors.fill: parent; radius: skim.corner
            source: still.frame; cache: false
            opacity: !!still.frame?1:0
            Behavior on opacity { NumberAnimation { duration: ink.ms(92) } }
        }
        Rectangle {
            visible: !!still.frame; x: 7; width: parent.width-14
            y: parent.height-5; height: 2; radius: 1; color: "#77000000"
            Rectangle { height: parent.height; radius: 1; width: parent.width*still.fraction; color: ink.accent }
        }
        Rectangle {
            visible: !!still.frame && parent.width>138; color: "#de0c1016"; radius: 6
            x: 10; y: parent.height-31; height: 21; width: clock.width+14
            Txt { id: clock; anchors.centerIn: parent; text: ink.clock(still.time,false); mono: true; px: 13; weight: 600; tone: "white" }
        }
    }
}
