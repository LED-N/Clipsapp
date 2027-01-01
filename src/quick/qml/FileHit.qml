import QtQuick

// Keep multi-selection intact when the pointer leaves a selected row. A plain
// click still follows Library's own selection and double-click rules.
Hit {
    id: area
    required property var shelf
    property var entry
    property point origin
    property bool dragged: false
    preventStealing: true
    onPressed: mouse=>{
        dragged=false
        origin=Qt.point(mouse.x,mouse.y)
    }
    onPositionChanged: mouse=>{
        if (!pressed || dragged || (mouse.buttons & Qt.LeftButton)===0 || studio.filesBusy) return
        if (Math.abs(mouse.x-origin.x)+Math.abs(mouse.y-origin.y)<Qt.styleHints.startDragDistance) return
        dragged=true
        ui.unhint(area)
        if (entry && !entry.selected) shelf.select(entry.path)
        studio.dragFiles(shelf.selection)
    }
}
