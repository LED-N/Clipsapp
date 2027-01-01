import QtQuick
import QtQuick.Shapes

Shape {
    id: cable
    property real bend
    property real fromX
    property real fromY
    property real toX
    property real toY
    property bool active
    property bool flying
    property color tone
    property real end: toY
    property bool built: false
    Component.onCompleted: Qt.callLater(()=>{ built=true })
    onToYChanged: if (built && active && !flying && ink.travel(1)) pulse.restart()
    Behavior on end { enabled: !cable.flying; NumberAnimation { duration: ink.ms(218); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
    preferredRendererType: Shape.CurveRenderer
    component Line: ShapePath {
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        startX: cable.fromX; startY: cable.fromY
        PathLine { x: cable.bend; y: cable.fromY }
        PathCubic {
            control1X: cable.bend+(cable.toX-cable.bend)*.49; control1Y: cable.fromY
            control2X: cable.toX-(cable.toX-cable.bend)*.45; control2Y: cable.end
            x: cable.toX-7; y: cable.end
        }
        PathLine { x: cable.toX; y: cable.end }
    }
    Line { strokeColor: ink.bg; strokeWidth: 11 }
    Line { strokeColor: ink.alpha(cable.tone,cable.active?.095:0); strokeWidth: 7 }
    Line { strokeColor: ink.alpha(cable.tone,.88); strokeWidth: 3; strokeStyle: cable.active?ShapePath.SolidLine:ShapePath.DashLine; dashPattern: [1.4,2.1] }
    PathInterpolator {
        id: streak
        path: Path {
            startX: cable.bend; startY: cable.fromY
            PathCubic {
                control1X: cable.bend+(cable.toX-cable.bend)*.49; control1Y: cable.fromY
                control2X: cable.toX-(cable.toX-cable.bend)*.45; control2Y: cable.end
                x: cable.toX-7; y: cable.end
            }
            PathLine { x: cable.toX; y: cable.end }
        }
    }
    Rectangle {
        id: needle
        visible: pulse.running && !cable.flying
        x: streak.x-5; y: streak.y-1.5
        width: 10; height: 3; radius: 1.5; rotation: streak.angle
        color: "#f4ffff"; opacity: Math.min(1,streak.progress*11)*(1-streak.progress)
    }
    NumberAnimation { id: pulse; target: streak; property: "progress"; from: 0; to: 1; duration: 730; easing.type: Easing.BezierSpline; easing.bezierCurve: [.38,.09,.19,1,1,1] }
}
