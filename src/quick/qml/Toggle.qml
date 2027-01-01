import QtQuick

Item {
    id: toggle
    property bool checked: false
    property color tone: ink.accent
    property real cy: height/2
    property real cx: width/2
    property var tip: ""
    signal flipped(bool value)
    width: 44; height: 34
    x: cx-width/2; y: cy-height/2
    opacity: enabled?1:.43
    Rectangle {
        anchors.centerIn: parent
        width: 38; height: 22; radius: 11
        color: toggle.checked?toggle.tone:ink.mix(ink.soft,ink.text,tap.hover?.29:.21)
        Behavior on color { ColorAnimation { duration: ink.ms(160) } }
        Rectangle {
            width: tap.pressed?19:16; height: 16; radius: 8
            x: toggle.checked?parent.width-width-3:3; y: 3
            color: toggle.checked?ink.bg:ink.sub
            Behavior on x { NumberAnimation { duration: ink.ms(218); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.spring } }
            Behavior on width { NumberAnimation { duration: ink.ms(95) } }
        }
    }
    Hit { id: tap; Accessible.role: Accessible.CheckBox; Accessible.checked: toggle.checked; tip: toggle.tip; onClicked: toggle.flipped(!toggle.checked) }
}
