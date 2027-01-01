import QtQuick

Item {
    id: hint
    property bool sample: false
    objectName: sample?"example":"hint"
    property var owner: null
    property var spec: ({title:""})
    property real arrowX: 0
    property bool above: false
    property bool shown: sample
    property var pending
    onOwnerChanged: if (!owner && !sample) shown=false
    readonly property var pairs: spec.lines || []
    readonly property color surface: ink.mix(ink.bg,ink.text,.107)
    readonly property color edge: ink.mix(ink.bg,ink.text,.243)
    readonly property real keyWidth: spec.key ? key.implicitWidth+21 : 0
    width: Math.max(pairs.length?375:spec.detail?346:104,Math.min(460,Math.ceil(label.implicitWidth)+39+(keyWidth?keyWidth+23:0)+(spec.icon?28:0)))
    readonly property real titleExtra: 22*Math.max(0,label.lineCount-1)
    height: titleExtra+(pairs.length?64+57*pairs.length:spec.detail?61+description.lineCount*22:52)
    visible: opacity>0
    opacity: shown?1:0
    transform: Translate { id: offset }
    Behavior on opacity { NumberAnimation { duration: ink.reduced?90:ink.ms(145); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
    NumberAnimation {
        id: appear; target: offset; property: "y"
        from: hint.above?4:-4; to: 0; duration: 145; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve
    }
    function queue(item, value) {
        if (!item || !item.visible || !value) return
        shown=false
        owner=item
        pending=typeof value==="string"?ink.tip(value):value
        timer.restart()
    }
    function dismiss(item) {
        if (item && owner!==item) return
        shown=false
        timer.stop()
        owner=null
    }
    function updateText(item, value) {
        if (sample || item!==owner) return
        if (!value) { dismiss(item); return }
        const next=typeof value==="string"?ink.tip(value):value
        if (pending && next.title===pending.title && next.key===pending.key && next.detail===pending.detail && next.icon===pending.icon && !next.lines?.length && !pending.lines?.length) return
        pending=next
        if (shown) place()
    }
    function place() {
        let item=owner
        if (!item || !item.visible || !item.enabled || item.containsMouse===false) { dismiss(); return }
        spec=pending
        const pt=item.mapToItem(parent,item.width/2,item.height)
        const a=item.mapToItem(parent,item.width/2,0)
        // Keep the entire review strip accessible, even if a small hint
        // could fit below it. The original switches at y=784 on a 1000px page.
        above=pt.y+12+height>parent.height-10 || (pt.y>parent.height*.784 && a.y>height+21)
        x=Math.round(Math.max(12,Math.min(parent.width-12-width,pt.x-width/2)))
        y=Math.round(Math.max(9,Math.min(parent.height-10-height,above?a.y-height-12:pt.y+12)))
        arrowX=Math.max(18,Math.min(pt.x-x,width-18))
        if (!shown && ink.travel(1)) appear.restart()
        shown=true
    }
    Timer { id: timer; interval: 440; onTriggered: hint.place() }
    Repeater {
        model: 4
        Rectangle {
            required property int index
            x: -index*2; y: 4-index; width: hint.width+4*index; height: hint.height+4*index; radius: 14+index
            color: "#020608"; opacity: .14-.022*index
        }
    }
    Rectangle { anchors.fill: parent; color: hint.surface; border.color: hint.edge; radius: 13 }
    Rectangle {
        x: hint.arrowX-6; y: (hint.above?parent.height:0)-6; width: 12; height: 12
        color: hint.surface; border.color: hint.edge; rotation: 45
    }
    Rectangle { x: hint.arrowX-10; y: hint.above?parent.height-11:1; width: 20; height: 10; color: hint.surface }
    Glyph { cx: 27; cy: 26; name: hint.spec.icon||""; tone: name==="trash"?ink.red:ink.accent }
    Txt {
        id: label
        x: hint.spec.icon?44:18; cy: 25+hint.titleExtra/2
        text: hint.spec.title||""; px: 16; weight: 600
        width: parent.width-x-18-(hint.keyWidth?hint.keyWidth+16:0)
        wrapMode: Text.Wrap; maximumLineCount: 8
    }
    Rectangle {
        visible: !!hint.keyWidth; width: hint.keyWidth; height: 26; radius: 6
        x: hint.width-width-13; y: 13; color: ink.mix(ink.bg,ink.text,.055); border.color: ink.line
        Txt { id: key; anchors.centerIn: parent; text: hint.spec.key||""; px: 13; weight: 600; tone: ink.sub }
    }
    Txt {
        id: description; x: 18; y: 45+hint.titleExtra; width: parent.width-38
        visible: !!hint.spec.detail; text: hint.spec.detail||""; tone: ink.sub
        wrapMode: Text.Wrap; lineHeight: 22; lineHeightMode: Text.FixedHeight; maximumLineCount: 12
    }
    Rectangle { visible: !!hint.pairs.length; x: 18; y: 48+hint.titleExtra; width: parent.width-36; height: 1; color: hint.edge }
    Repeater {
        model: hint.pairs
        Item {
            required property var modelData
            required property int index
            x: 18; y: 49+hint.titleExtra+index*57; width: hint.width-36; height: 57
            Txt { cy: 23; text: parent.modelData[0]; weight: 600; tone: ink.accent }
            Txt { cy: 45; width: parent.width; text: parent.modelData[1]; px: 14; tone: ink.sub }
        }
    }
}
