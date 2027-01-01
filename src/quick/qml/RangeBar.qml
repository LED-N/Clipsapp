import QtQuick

Item {
    id: bar
    property bool trimmable: true
    property bool showTimes: false
    property real mid: 31
    property real span: Math.max(1,deck.duration)
    property real leftHandle: width*deck.begin/span
    property real rightHandle: width*deck.end/span
    property real head: width*deck.position/span
    property color tone: trimmable && deck.omit ? ink.red : ink.accent
    property bool dragging: scrub.pressed || trim.pressed
    objectName: "review-range"
    implicitHeight: showTimes?80:60
    function toTime(x) { return Math.round(Math.max(0,Math.min(width,x))*span/width) }
    Rectangle { width: parent.width; height: 8; y: bar.mid-4; radius: 4; color: ink.border }
    Rectangle { x: bar.trimmable?bar.leftHandle:0; width: bar.trimmable?Math.max(0,bar.rightHandle-x):bar.head; height: 8; y: bar.mid-4; radius: 4; color: bar.tone }
    Repeater {
        model: 31
        Hairline { localScale: bar.parent?.scale || 1; required property int index; x: bar.width*index/30; y: bar.mid+10; height: index%5?3:7; color: ink.border }
    }
    MouseArea {
        id: scrub
        onReleased: deck.finishSeek()
        onCanceled: deck.finishSeek()
        x: -7; y: bar.mid-12; width: parent.width+14; height: 36
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse=>deck.seek(bar.toTime(mouse.x-7))
        onPositionChanged: mouse=>{ if (pressed) deck.seek(bar.toTime(mouse.x-7)) }
    }
    Repeater {
        model: deck.marks
        Item {
            id: pin; objectName: "reviewMark-"+modelData.time
            required property var modelData
            width: 21; height: 20; x: bar.width*modelData.time/bar.span-width/2; y: bar.mid-30
            Glyph { anchors.centerIn: parent; name: ui.selectedMark===pin.modelData.time?"flagfill":"flag"; d: 15; tone: ink.gold }
            Hit { tip: ink.tip(pin.modelData.label||qsTr("Signet"),"flag",pin.modelData.clock); onClicked: if (bar.trimmable) deck.seek(pin.modelData.time); else ui.selectMark(pin.modelData.time)
                  onDoubleClicked: if (!bar.trimmable) { ui.selectMark(pin.modelData.time); ui.go(3,3) } }
        }
    }
    Item {
        x: bar.head-10; y: bar.mid-32; width: 20; height: 20
        Rectangle { visible: bar.trimmable; x: 9; y: 16; width: 2; height: 30; color: ink.text }
        Rectangle { visible: !bar.trimmable; x: 3; y: 25; width: 14; height: 14; radius: 7; color: ink.text }
        Glyph { visible: bar.trimmable; cx: 10; cy: 11; name: "flagfill"; d: 14; tone: ink.text }
        Hit {
            enabled: bar.trimmable
            tip: ink.tip(qsTr("Autour du curseur"),"cut","",qsTr("Sélectionner douze secondes autour de cette image."))
            onClicked: {
                const edge=deck.omit?50:0
                const start=Math.max(edge,Math.min(deck.position-6000,deck.duration-12000-edge))
                deck.pause()
                deck.shareRange(start,start+12000)
            }
        }
    }
    Repeater {
        model: bar.trimmable?2:0
        Item {
            required property int index
            x: (index===0?bar.leftHandle:bar.rightHandle)-5
            width: 10; height: 28; y: bar.mid-14
            scale: trim.pressed && trim.handle===index ? 1+ink.travel(.11):1
            Behavior on scale { NumberAnimation { duration: ink.ms(121) } }
            Rectangle { anchors.fill: parent; radius: 3; color: bar.tone }
            Rectangle { anchors.centerIn: parent; width: 1.5; height: 12; color: ink.on }
            Txt { visible: bar.showTimes; x: (parent.width-width)/2; cy: 48; text: ink.clock(parent.index?deck.end:deck.begin,false); mono: true; px: 13; weight: 600; tone: bar.tone }
        }
    }
    MouseArea {
        id: trim; enabled: bar.trimmable
        property int handle: -1
        property bool nearLeft: Math.abs(mouseX-10-bar.leftHandle)<11
        property bool nearRight: Math.abs(mouseX-10-bar.rightHandle)<11
        x: -10; y: bar.mid-16; width: parent.width+20; height: 32
        hoverEnabled: true
        cursorShape: nearLeft || nearRight || pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
        onPressed: mouse=>{
            if (!nearLeft && !nearRight) { mouse.accepted=false; return }
            deck.pause(); deck.settle()
            handle=nearLeft && (!nearRight || mouse.x-10<(bar.leftHandle+bar.rightHandle)/2) ? 0:1
        }
        onPositionChanged: mouse=>{
            if (!pressed || handle<0) return
            const t=bar.toTime(mouse.x-10)
            if (handle===0) deck.shareRange(Math.min(deck.end-50,t),deck.end)
            else deck.shareRange(deck.begin,Math.max(deck.begin+50,t))
            deck.seek(handle===0?deck.begin:Math.max(deck.begin,deck.end-1))
        }
        onReleased: { deck.finishSeek(); deck.settle(); handle=-1 }
        onCanceled: { deck.finishSeek(); deck.settle(); handle=-1 }
    }
}
