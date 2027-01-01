import QtQuick

Rectangle {
    id: mark
    property bool checked
    property bool mixed: false
    property bool photo: false
    property real cx: width/2
    property real cy: height/2
    width: photo?20:17; height: width; radius: photo?6:4
    x: cx-width/2; y: cy-height/2
    color: checked||mixed ? ink.accent : photo?"#a3101019":"transparent"
    border.color: checked||mixed ? ink.accent : photo?"#9bffffff":ink.border
    border.width: 1.2
    Glyph { anchors.centerIn: parent; d: parent.width*.82; name: mark.mixed?"minus":"check"; tone: ink.on
            scale: mark.checked||mark.mixed?1:0; Behavior on scale { NumberAnimation { duration: ink.ms(145); easing.type: Easing.OutBack } } }
    Behavior on color { ColorAnimation { duration: ink.ms(112) } }
}
