import QtQuick

Item {
    id: button
    property string text: ""
    property string icon: ""
    property int variant: 0 // 0 standard, 1 primary, 2 selected, 3 quiet, 4 destructive, 5 outline
    property var tip: ""
    property bool caret: false
    property bool alignLeft: false
    property real inset: 14
    property real cy: height/2
    property real radius: ink.radius
    property real glyphSize: text ? 17 : 18
    property real px: 15
    property int weight: 600
    property real angle: 0
    property bool mono: false
    property color tone: variant===1 ? ink.on : variant===2 ? ink.accent : variant===3 ? (tap.hover ? ink.text : ink.sub) : variant===4 ? ink.red : ink.text
    property color base: variant===1 ? ink.accent : variant===2 ? ink.tint : variant===4 ? ink.mix(ink.bg,ink.red,.095) : variant===3 || variant===5 ? "transparent" : ink.pan
    property color edge: variant===0 ? ink.line : variant===4 ? ink.mix(ink.bg,ink.red,.17) : variant===5 ? ink.border : "transparent"
    property bool available: true
    readonly property bool hovered: tap.hover
    readonly property bool down: tap.pressed
    readonly property int content: title.implicitWidth + (icon ? glyphSize+(text?9:0) : 0) + (caret?24:0)
    signal clicked()
    width: implicitWidth
    implicitWidth: text ? content + 2*inset : height
    implicitHeight: 40
    y: cy-height/2
    opacity: available && enabled ? 1 : .47
    scale: down && available ? 1-ink.travel(.035) : 1
    Behavior on scale { NumberAnimation { duration: ink.ms(135); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
    Rectangle {
        anchors.fill: parent
        radius: button.radius
        color: button.base
        gradient: button.variant===1 && ink.buttons ? ink.buttonRamp : null
        border.color: button.edge
        border.width: button.edge.a>0 ? 1 : 0
        Rectangle {
            anchors.fill: parent
            radius: button.radius
            color: button.variant===1 && button.down ? "#181818" : button.variant===4 ? ink.red : ink.text
            opacity: !button.available ? 0 : button.down ? .105 : button.hovered ? (button.variant===1?.105:.055) : 0
            Behavior on opacity { NumberAnimation { duration: ink.ms(135) } }
        }
    }
    Glyph {
        name: button.icon
        d: button.glyphSize
        tone: button.tone
        angle: button.angle
        cx: (button.alignLeft ? button.inset : Math.max(4,(button.width-button.content)/2))+width/2
        cy: button.height/2
        visible: !!button.icon
    }
    Txt {
        id: title
        text: button.text
        mono: button.mono
        weight: button.weight
        px: button.px
        tone: button.tone
        cy: button.height/2
        x: (button.alignLeft?button.inset:Math.max(4,(button.width-button.content)/2)) + (button.icon?button.glyphSize+9:0)
        width: Math.max(0,button.width-x-(button.caret?32:4))
        visible: !!button.text
    }
    Loader {
        active: button.caret
        x: button.width-27.5; y: (button.height-15)/2
        sourceComponent: Glyph { name: "down"; d: 15; tone: button.tone }
    }
    Hit {
        id: tap
        accessible: button.text || (typeof tip==="string"?tip:tip?.title||"")
        tip: button.tip
        cursorShape: button.available ? Qt.PointingHandCursor : Qt.ArrowCursor
        keyboard: button.available
        onClicked: if (button.available) button.clicked()
    }
}
