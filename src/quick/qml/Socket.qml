import QtQuick

Rectangle {
    id: socket
    property color tone
    width: 18; height: 18; radius: 9; color: ink.bg; border.width: 1.3; border.color: ink.mix(ink.bg,tone,.42)
    Rectangle { anchors.centerIn: parent; width: 9; height: 9; radius: 5; color: socket.tone }
    Rectangle { x: 6; y: 6; width: 4; height: 4; radius: 2; color: "#34ffffff" }
}
