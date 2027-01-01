import QtQuick

Rectangle {
    id: bar
    property var labels: []
    property var icons: []
    property var tips: []
    property int current: 0
    property int px: 14
    property color tone: ink.accent
    property real gap: 3
    readonly property int count: Math.max(labels.length,icons.length)
    readonly property real cell: (width-2*gap)/Math.max(count,1)
    property real cy: height/2
    signal picked(int index)
    implicitHeight: 40
    y: cy-height/2
    color: ink.alpha(ink.text,.016)
    radius: ink.radius
    border.color: ink.line
    SlidingFill {
        x: position
        y: bar.gap
        height: parent.height-2*bar.gap
        width: bar.cell
        color: ink.mix(ink.bg,bar.tone,.17)
        alongX: true
        target: bar.current<0?-1:bar.gap+bar.cell*bar.current
        radius: Math.max(4,bar.radius-2)
        duration: 265
    }
    Repeater {
        model: bar.count
        delegate: Btn {
            required property int index
            x: bar.gap+index*bar.cell; width: bar.cell
            y: bar.gap; height: parent.height-2*bar.gap
            text: bar.labels[index] || ""
            icon: bar.icons[index] || ""
            tip: bar.tips[index] || ""
            variant: 3
            px: bar.px
            tone: index===bar.current ? bar.tone : hovered ? ink.text : ink.sub
            onClicked: bar.picked(index)
        }
    }
}
