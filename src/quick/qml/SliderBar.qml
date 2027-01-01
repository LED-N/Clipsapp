import QtQuick

Item {
    id: rail
    property real value: 0
    property real low: 0
    property real high: 100
    property real stride: 1
    property real cy: height/2
    property real diameter: 13
    property real weight: 5
    property color tone: ink.accent
    property color track: ink.border
    property var tip: ""
    property bool keyboard: true
    readonly property real ratio: Math.max(0,Math.min(1,(value-low)/Math.max(.00001,high-low)))
    readonly property bool down: area.pressed
    signal moved(real to)
    signal released()
    function updateValue(x) {
        const val=low+(high-low)*Math.min(1,Math.max(0,(x-diameter/2)/Math.max(1,width-diameter)))
        moved(stride?Math.round(val/stride)*stride:val)
    }
    implicitHeight: 34; y: cy-height/2
    opacity: enabled?1:.45
    Rectangle {
        x: rail.diameter/2; width: Math.max(1,rail.width-rail.diameter); height: rail.weight; radius: height/2
        y: (rail.height-height)/2; color: rail.track
        Rectangle { width: parent.width*rail.ratio; height: parent.height; radius: height/2; color: rail.tone }
        Rectangle {
            x: parent.width*rail.ratio-width/2; y: (parent.height-height)/2
            width: rail.diameter; height: width; color: rail.tone; radius: width/2
            border.width: 1; border.color: ink.alpha(ink.soft,.78)
            scale: area.pressed?1.19:area.hover?1.09:1
            Behavior on scale { NumberAnimation { duration: ink.ms(119); easing.type: Easing.OutCubic } }
        }
    }
    Hit {
        id: area
        keyboard: rail.keyboard
        Accessible.role: Accessible.Slider
        tip: rail.tip
        preventStealing: true
        onPressed: mouse=>{ if (mouse) rail.updateValue(mouse.x) }
        onPositionChanged: mouse=>{ if (pressed) rail.updateValue(mouse.x) }
        onReleased: rail.released()
        Keys.onLeftPressed: rail.moved(Math.max(rail.low,rail.value-rail.stride))
        Keys.onRightPressed: rail.moved(Math.min(rail.high,rail.value+rail.stride))
    }
}
