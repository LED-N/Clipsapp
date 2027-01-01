import QtQuick

Rectangle {
    id: badge
    property alias text: caption.text
    property alias px: caption.px
    property color tone: ink.accent
    property real cy: height/2
    height: 26; width: caption.implicitWidth+22; radius: height/2; y: cy-height/2
    color: ink.mix(ink.bg,tone,.12)
    Txt { id: caption; anchors.centerIn: parent; weight: 600; px: 13; tone: badge.tone }
}
