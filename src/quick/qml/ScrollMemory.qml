import QtQuick

// Library pages are unloaded while editing. Restore a file, not just a
// scrollbar percentage, so that a newer capture can be inserted above it.
Item {
    id: anchor
    required property var view
    required property var shelf
    property bool waiting: true
    function remember() {
        whenStill.stop()
        if (waiting || !view.visible || !view.count) return
        const row=view.indexAt(3,view.contentY+1)
        const item=row<0?null:view.itemAtIndex(row)
        if (item && item.height>0) shelf.rememberScroll(row,(view.contentY-item.y)/item.height)
    }
    function schedule() {
        waiting=true
        Qt.callLater(restore)
    }
    function restore() {
        if (!waiting) return
        waiting=false
        if (!view.visible || !view.count) return
        const target=shelf.scrollTarget()
        if (target.x<0) { view.positionViewAtBeginning(); return }
        view.positionViewAtIndex(target.x,ListView.Beginning)
        const item=view.itemAtIndex(target.x)
        if (item && !view.atYEnd) view.contentY=item.y+item.height*target.y
    }
    Timer { id: whenStill; interval: 85; onTriggered: anchor.remember() }
    Component.onCompleted: schedule()
    Connections {
        target: anchor.view
        function onVisibleChanged() { if (anchor.view.visible) anchor.schedule() }
        function onContentYChanged() { if (!anchor.waiting && anchor.view.visible) whenStill.restart() }
        function onMovementEnded() { anchor.remember() }
    }
    Connections {
        target: anchor.shelf
        function onArranged() { anchor.schedule() }
        function onReturnToStart() { anchor.schedule() }
        function onReveal(row) {
            if (row<0 || !anchor.view.visible) return
            anchor.waiting=false
            Qt.callLater(()=>{ if (anchor.view.visible && row<anchor.view.count) anchor.view.positionViewAtIndex(row,ListView.Contain) })
        }
    }
}
