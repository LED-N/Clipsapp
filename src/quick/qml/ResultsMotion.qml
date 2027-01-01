import QtQuick

// Move only the results. Hover targets travel with their delegates, while the
// sidebar and the filter being used stay put. Typing in search stays immediate.
Item {
    id: motion
    required property var shelf
    required property Item view
    property bool built: false
    property int dx: 0
    property int dy: 0
    property int span: 0
    readonly property Translate offset: Translate {}
    readonly property bool grid: shelf.grid
    readonly property string filter: [shelf.filter,shelf.summary.game,shelf.period,shelf.sortKey,shelf.descending,shelf.starsOnly].join("/")
    Component.onCompleted: built=true
    onGridChanged: if (built) Qt.callLater(switchView)
    onFilterChanged: if (built) Qt.callLater(narrow)
    function switchView() { start(grid?-27:27,0,320) }
    function narrow() { start(0,8,190) }
    function start(x,y,ms) {
        if (!view.visible || !studio.visible || ui.modal || ui.fullscreen || !ink.animate) return
        dx=ink.travel(x)
        dy=ink.travel(y)
        span=ink.ms(ms)
        slide.restart()
    }
    ParallelAnimation {
        id: slide
        NumberAnimation { target: motion.offset; property: "x"; from: motion.dx; to: 0; duration: motion.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        NumberAnimation { target: motion.offset; property: "y"; from: motion.dy; to: 0; duration: motion.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        NumberAnimation { target: motion.view; property: "opacity"; from: ink.reduced?.42:.155; to: 1; duration: motion.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
    }
}
