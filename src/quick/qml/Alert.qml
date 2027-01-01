import QtQuick

Item {
    id: alert
    width: 404; height: 112
    property string heading
    property string body
    property string glyph: "logo"
    StudioPalette { id: ink }
    Rectangle {
        id: card
        x: 2; y: 2; width: parent.width-4; height: parent.height-4
        radius: ink.panel
        color: ink.mix(ink.bg,ink.accent,.085); border.color: ink.mix(ink.bg,ink.accent,.36)
        Rectangle { y: 14; width: 4; height: parent.height-28; color: alert.glyph==="warn"?ink.gold:ink.accent; radius: 2 }
        Glyph { cx: 48; cy: 54; name: alert.glyph; d: 45; tone: alert.glyph==="warn"?ink.gold:ink.accent }
        Txt { x: 87; cy: 38; width: parent.width-x-15; text: alert.heading; px: 18; weight: 700 }
        Txt { x: 87; cy: 73; width: parent.width-x-15; text: alert.body; elide: Text.ElideMiddle; tone: ink.sub }
        SequentialAnimation {
            running: true
            ParallelAnimation {
                NumberAnimation { target: card; property: "opacity"; from: 0; to: 1; duration: ink.ms(147) }
                NumberAnimation { target: card; property: "y"; from: 2+ink.travel(24); to: 2; duration: ink.ms(315); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.spring }
            }
            PauseAnimation { duration: 3000-ink.ms(315)-ink.ms(160) }
            ParallelAnimation {
                NumberAnimation { target: card; property: "opacity"; to: 0; duration: ink.ms(160) }
                NumberAnimation { target: card; property: "y"; to: 2+ink.travel(8); duration: ink.ms(156); easing.type: Easing.InQuad }
            }
            ScriptAction { script: studio.dismissAlert() }
        }
    }
}
