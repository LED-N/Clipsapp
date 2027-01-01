import QtQuick

Rectangle {
    id: wave
    property color tone
    property var level
    property bool live
    property var history: []
    property int tail: 0
    readonly property int peak: Math.max(level?.x||0,level?.y||0)
    onLiveChanged: if (!live) { history=[]; tail=0 }
    onActiveChanged: if (!active) { history=[]; tail=0 }
    Timer {
        interval: 65; repeat: true; running: wave.active && wave.live && (wave.peak>0 || wave.tail>0)
        onTriggered: {
            wave.history=[wave.peak].concat(wave.history.slice(0,32))
            wave.tail=wave.peak?33:Math.max(0,wave.tail-1)
        }
    }
    property bool active
    signal clicked()
    width: 150; height: 48; radius: 24
    gradient: Gradient {
        GradientStop { position: 0; color: ink.mix(ink.bg,wave.tone,hit.hover?.19:.1) }
        GradientStop { position: 1; color: ink.mix(ink.bg,wave.tone,.038) }
    }
    border.color: ink.mix(ink.bg,tone,hit.hover?.56:.25)
    Repeater {
        model: 33
        delegate: Rectangle {
            required property int index
            readonly property real sine: Math.sin(Math.PI*index/33)
            x: 16+index*2.88; y: 24-height/2
            width: 2.1; radius: 1.02; color: ink.mix(ink.bg,wave.tone,.52+.48*sine)
            height: 2.7+(wave.history[32-index]||0)*(.36+.51*sine)
            Behavior on height { NumberAnimation { duration: ink.ms(62) } }
        }
    }
    Rectangle { x: hit.hover?115:113; y: 10; width: 28; height: 28; radius: 14; color: ink.mix(ink.bg,wave.tone,.14)
        Behavior on x { NumberAnimation { duration: ink.ms(175) } }
        Glyph { cx: 14; cy: 14; d: 15; name: "arrow"; angle: 45; tone: wave.tone }
    }
    Hit { id: hit; tip: qsTr("Piste de destination"); onClicked: wave.clicked() }
}
