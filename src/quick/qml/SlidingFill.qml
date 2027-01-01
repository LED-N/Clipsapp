import QtQuick

// A single opaque selection travels behind the labels. Its three stages use
// the timing and stretch of Panorama 05 without sampling or blurring a backdrop.
Rectangle {
    id: fill
    property real target: 0
    property bool alongX: false
    property bool ready: false
    property bool follow: false
    property int duration: 393
    property real origin: 0
    property real destination: 0
    property real phase: 3
    property int span: 0
    readonly property real distance: destination-origin
    readonly property real reach: Math.min(alongX?1.24:1.68,(alongX?1.12:1.26)+Math.abs(distance)/960)
    readonly property real tail: destination+Math.sign(distance)*2.56
    readonly property real middle: origin+distance*.39
    readonly property real position: !ready?target:phase<=1 ? origin+(middle-origin)*phase :
            phase<2 ? middle+(tail-middle)*(phase-1) : tail+(destination-tail)*(phase-2)
    readonly property real longScale: phase<1 ? 1+(reach-1)*phase : phase<2 ? reach+(.93-reach)*(phase-1) : .93+.07*(phase-2)
    readonly property real shortScale: phase<1 ? 1-.09*phase : phase<2 ? .91+.13*(phase-1) : 1.04-.04*(phase-2)
    color: ink.tint
    radius: ink.radius
    y: alongX ? 0 : position
    x: alongX ? position : 0
    visible: target>=0
    onTargetChanged: {
        const at=position
        const enter=destination<0
        motion.stop(); appear.stop()
        origin=at
        destination=target
        phase=3; opacity=1
        if (!ready || !visible || follow || !ink.animate) return
        if (ink.reduced || enter) { appear.restart(); return }
        if (Math.abs(at-target)<1) return
        span=alongX?duration:Math.min(570,Math.round(duration+Math.abs(at-target)*.24))
        phase=0
        motion.start()
    }
    Component.onCompleted: {
        origin=target; destination=target
        Qt.callLater(()=>{ ready=true })
    }
    transform: Scale {
        origin.x: fill.width/2; origin.y: fill.height/2
        xScale: fill.alongX ? fill.longScale : fill.shortScale
        yScale: fill.alongX ? fill.shortScale : fill.longScale
    }
    NumberAnimation { id: appear; target: fill; property: "opacity"; from: 0; to: 1; duration: ink.reduced?110:260; easing.type: Easing.OutCubic }
    SequentialAnimation {
        id: motion
        NumberAnimation { target: fill; property: "phase"; from: 0; to: 1; duration: Math.round(fill.span*.34); easing.type: Easing.BezierSpline; easing.bezierCurve: [.4,0,.7,.72,1,1] }
        NumberAnimation { target: fill; property: "phase"; from: 1; to: 2; duration: Math.round(fill.span*.44); easing.type: Easing.BezierSpline; easing.bezierCurve: [.18,.5,.26,1,1,1] }
        NumberAnimation { target: fill; property: "phase"; from: 2; to: 3; duration: Math.round(fill.span*.22); easing.type: Easing.OutQuad }
    }
}
