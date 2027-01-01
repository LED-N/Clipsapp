import QtQuick

Item {
    id: root
    property var disk: studio.disk
    property real cy: height/2
    property color tone: disk.used>.93?ink.gold:ink.accent
    property bool dot: true
    height: 26; y: cy-height/2
    Rectangle {
        width: parent.width; height: 4; radius: 2; color: ink.border; y: parent.height/2-height/2
        Rectangle {
            width: parent.width*(root.disk.used||0); height: parent.height; radius: parent.radius; color: root.tone
            Behavior on width { NumberAnimation { duration: ink.ms(325); easing.type: Easing.OutCubic } }
            Rectangle { x: parent.width-6; y: -4; width: 12; height: 12; radius: 6; color: root.tone; visible: root.dot }
        }
    }
    HoverHandler { onHoveredChanged: if (hovered) ui.hint(root,ink.tip(qsTr("Stockage local"),"storage","",ink.bytes(root.disk.total-root.disk.available)+qsTr(" utilisés sur ")+ink.bytes(root.disk.total))); else ui.unhint(root) }
}
