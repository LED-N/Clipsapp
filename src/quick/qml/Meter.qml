import QtQuick

Item {
    id: meter
    property color tone
    property int leftLevel
    property int rightLevel
    height: 22
    Repeater {
        model: 64
        delegate: Rectangle {
            required property int index
            readonly property int k: index%32
            readonly property int n: index<32?meter.leftLevel:meter.rightLevel
            x: k*meter.width/32; y: index<32?0:12; width: meter.width/32-1.85; height: 8.7; radius: 1.9
            color: k<n?ink.mix(ink.bg,meter.tone,.58+.42*k/31):ink.mix(ink.bg,ink.text,.13)
        }
    }
    HoverHandler { onHoveredChanged: if (hovered) ui.hint(meter,ink.tip(qsTr("Niveau capté"),"wave","",qsTr("Canaux gauche et droit avant le réglage du volume de lecture."))); else ui.unhint(meter) }
}
