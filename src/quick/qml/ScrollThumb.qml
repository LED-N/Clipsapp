import QtQuick

Item {
    id: thumb
    required property var view
    parent: view.parent
    z: 5
    readonly property real extent: Math.max(1,view.contentHeight-view.height)
    readonly property bool engaged: drag.containsMouse || drag.pressed
    readonly property bool scrollable: view.visible && view.height>1 && view.contentHeight>view.height+1
    property real startY
    x: view.x+view.width-9
    y: view.y+(view.height-height)*Math.max(0,Math.min(1,(view.contentY-view.originY)/extent))
    height: Math.min(view.height,Math.max(33,view.height*view.height/Math.max(1,view.contentHeight)))
    width: 14
    enabled: scrollable
    visible: opacity>0
    opacity: scrollable?1:0
    Behavior on opacity { NumberAnimation { duration: ink.ms(165) } }
    Rectangle {
        anchors.centerIn: parent
        width: drag.pressed?7:thumb.engaged?6:4
        height: parent.height-2
        radius: width/2
        color: thumb.engaged?ink.accent:ink.mix(ink.soft,ink.accent,thumb.view.moving?.78:.47)
        Behavior on color { ColorAnimation { duration: ink.ms(145) } }
        Behavior on width { NumberAnimation { duration: ink.ms(144); easing.type: Easing.OutCubic } }
    }
    MouseArea {
        id: drag
        anchors.fill: parent
        hoverEnabled: true; preventStealing: true
        cursorShape: pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
        onPressed: mouse=>{ thumb.view.cancelFlick(); thumb.startY=mouse.y }
        onPositionChanged: mouse=>{
            if (!pressed || thumb.height>=thumb.view.height) return
            const pt=mapToItem(thumb.parent,mouse.x,mouse.y)
            const position=(pt.y-thumb.view.y-thumb.startY)/(thumb.view.height-thumb.height)
            thumb.view.contentY=thumb.view.originY+thumb.extent*Math.max(0,Math.min(1,position))
        }
    }
}
