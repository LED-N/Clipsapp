import QtQuick
import Clipsapp 1.0

Panel {
    id: ruler
    objectName: "editor-timeline"
    property int zoom: 1
    property real origin: 0
    readonly property real length: Math.max(1,deck.duration)
    readonly property int maximum: Math.max(1,Math.min(256,Math.pow(2,Math.floor(Math.log2(length/330)))))
    readonly property real span: length/zoom
    readonly property real leftEdge: 197
    readonly property real view: Math.max(1,width-leftEdge-24)
    readonly property real extent: height-63
    // Make the available strip useful on clips with a single mixed track.
    readonly property real film: Math.max(42,Math.round(extent*(ed.n===0?1:ed.n===1?.57:ed.n===2?.434:1/3.2)))
    readonly property real lineHeight: (extent-film-4)/Math.max(1,Math.min(3,ed.n))
    readonly property bool exactTicks: span<6000 || (span<60000 && (span%6000!==0 || origin%1000!==0))
    readonly property real a: tx(deck.begin)
    readonly property real b: tx(deck.end)
    readonly property real cursor: tx(deck.position)
    property bool following: !scrub.pressed && !pan.pressed && trim.handle<0
    function tx(at) { return (at-origin)*view/span }
    function clamp(at) { return Math.max(0,Math.min(length-span,at)) }
    function ms(x) { return Math.max(0,Math.min(length,Math.round(origin+x*span/view))) }
    function change(amount,focus=deck.position,ratio=.5) {
        zoom=Math.round(Math.min(maximum,Math.max(1,zoom*amount)))
        origin=clamp(focus-ratio*span)
    }
    function reset() { zoom=1; origin=0 }
    onOriginChanged: detail.restart()
    onSpanChanged: detail.restart()
    onLengthChanged: reset()
    onCursorChanged: if (following && deck.playing && (cursor<0 || cursor>view)) origin=clamp(deck.position-span*.10)
    Timer { id: detail; interval: 190; onTriggered: deck.viewRange(Math.round(ruler.origin),Math.round(ruler.span)) }
    Txt { x: 20; cy: 24; small: true; text: qsTr("Pistes") }
    Repeater {
        model: 7
        Item {
            required property int index
            x: ruler.leftEdge+index*ruler.view/6; height: ruler.height
            Txt {
                x: index===0?0:index===6?-width:-width/2; cy: 23; mono: true; px: 13; weight: 550; tone: ink.sub
                objectName: "editorTick"+parent.index
                readonly property real at: ruler.origin+parent.index*ruler.span/6
                text: ruler.exactTicks?ed.tc(at):ink.clock(at,false)
            }
            Hairline { y: 34; height: parent.height-46 }
        }
    }
    Glyph { cx: 30; cy: 43+ruler.film/2; name: "film"; d: 17; tone: ink.sub }
    Txt { x: 53; cy: 43+ruler.film/2; px: 14; weight: 600; tone: ink.sub; text: qsTr("Vidéo") }
    Rectangle { x: ruler.leftEdge; y: 43; width: ruler.view; height: ruler.film; radius: 5; color: ink.pan }
    ReelLayer {
        player: deck; x: ruler.leftEdge; y: 43; width: ruler.view; height: ruler.film
        start: ruler.origin; span: ruler.span
    }
    Flickable {
        id: rows
        x: 10; y: 47+ruler.film; width: parent.width-20; height: Math.max(0,ruler.extent-ruler.film-4)
        contentHeight: ed.n*ruler.lineHeight; clip: true; interactive: false; boundsBehavior: Flickable.StopAtBounds
        Repeater {
            model: ed.n
            delegate: Item {
                required property int index
                readonly property var audio: ed.audio[index]||{}
                readonly property color tone: audio.muted?ink.muted:ink.track(index)
                y: index*ruler.lineHeight; height: ruler.lineHeight; width: rows.width
                Btn {
                    x: 1; cy: height/2; height: parent.height; width: 128; icon: ed.sound(parent.index)
                    variant: 3; alignLeft: true; inset: 10; text: parent.audio.name||qsTr("Piste"); tone: parent.tone; px: 14
                    onClicked: ed.trackMenu(this,parent.index); tip: qsTr("Actions de la piste")
                }
                Btn { x: 134; cy: height/2; width: 36; height: parent.height; icon: parent.audio.muted?"muted":"speaker"; variant: 3; tone: parent.tone; glyphSize: 16
                      tip: parent.audio.muted?qsTr("Activer la piste"):qsTr("Couper la piste"); onClicked: ed.mute(parent.index) }
                Rectangle { x: ruler.leftEdge-10; y: 3; width: ruler.view; height: parent.height-6; radius: 5; color: ink.mix(ink.bg,parent.tone,.122) }
                ReelLayer {
                    player: deck; stream: parent.audio.stream??0
                    start: ruler.origin; span: ruler.span; tint: parent.tone
                    level: parent.audio.muted?0:(parent.audio.volume??100)/100
                    x: ruler.leftEdge-7; width: ruler.view-6; y: 4; height: Math.max(1,parent.height-8)
                }
            }
        }
    }
    ScrollThumb { view: rows }
    Item {
        x: ruler.leftEdge; width: ruler.view; y: 43; height: ruler.extent; clip: true
        Rectangle { width: Math.max(0,ruler.a); height: parent.height; color: "#b405070e"; visible: !deck.omit }
        Rectangle { x: ruler.b; width: Math.max(0,parent.width-x); height: parent.height; color: "#b405070e"; visible: !deck.omit }
        Repeater {
            model: ed.cut.cuts
            Rectangle {
                required property var modelData
                x: ruler.tx(modelData.begin); width: ruler.tx(modelData.end)-x; height: ruler.extent
                color: "#c015060b"; clip: true
                Rectangle { x: 0; width: parent.width; height: 2; color: ink.red }
                Repeater {
                    model: Math.min(125,Math.ceil(parent.width/13))
                    Hairline { required property int index; height: ruler.extent*1.6; y: -15; x: index*13; color: ink.alpha(ink.red,.14); rotation: -16; transformOrigin: Item.Top }
                }
            }
        }
        Rectangle {
            x: ruler.a; width: Math.max(0,ruler.b-ruler.a); height: ruler.extent
            color: "transparent"; border.width: 2; border.color: ed.trim; radius: 5
        }
    }
    MouseArea {
        id: scrub; objectName: "editorScrub"
        onReleased: deck.finishSeek()
        onCanceled: deck.finishSeek()
        x: ruler.leftEdge; y: 4; width: ruler.view; height: ruler.height-20
        cursorShape: Qt.PointingHandCursor
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        preventStealing: true
        property real began
        property real old
        onPressed: mouse=>{
            began=mouse.x; old=ruler.origin
            if (mouse.button===Qt.LeftButton) ed.jump(ruler.ms(mouse.x))
        }
        onPositionChanged: mouse=>{
            if (pressedButtons&Qt.LeftButton) deck.seek(ruler.ms(mouse.x))
            if (pressedButtons&Qt.MiddleButton) ruler.origin=ruler.clamp(old+(began-mouse.x)*ruler.span/width)
        }
        onWheel: wheel=>{
            const delta=wheel.angleDelta.y||wheel.angleDelta.x
            if (wheel.modifiers&Qt.ShiftModifier || wheel.angleDelta.x) ruler.origin=ruler.clamp(ruler.origin-(delta/120)*ruler.span/5)
            else if (ed.n>3 && wheel.y>rows.y && !(wheel.modifiers&Qt.ControlModifier))
                rows.contentY=Math.min(rows.contentHeight-rows.height,Math.max(0,rows.contentY-(delta/120)*ruler.lineHeight))
            else ruler.change(delta>0?2:.5,ruler.ms(wheel.x),wheel.x/width)
        }
    }
    Repeater {
        model: 2
        Rectangle {
            required property int index
            readonly property real pos: index===0?ruler.a:ruler.b
            visible: pos>=-1 && pos<=ruler.view+1
            x: ruler.leftEdge+pos-width/2; y: 42; width: trim.pressed && trim.handle===index ? 16:14; height: ruler.extent+2; radius: 5; color: ed.trim
            Behavior on width { NumberAnimation { duration: ink.ms(92) } }
            Repeater {
                model: 2
                Rectangle { required property int index; x: parent.width/2+(index?2:-2)-.7; y: parent.height/2-10; width: 1.4; height: 20; color: deck.omit?"#26070b":ink.on }
            }
        }
    }
    MouseArea {
        id: trim; objectName: "trim-handles"
        x: ruler.leftEdge-10; width: ruler.view+20; y: 40; height: ruler.extent+7
        z: 2; preventStealing: true; hoverEnabled: true
        property int handle: -1
        property real relative: mouseX-10
        property bool first: Math.abs(relative-ruler.a)<=11 && ruler.a>=-1
        property bool last: Math.abs(relative-ruler.b)<=11 && ruler.b<=ruler.view+1
        cursorShape: first || last || handle>=0 ? Qt.SizeHorCursor : Qt.PointingHandCursor
        onPressed: mouse=>{
            if (!first && !last) { mouse.accepted=false; return }
            deck.pause(); deck.settle()
            handle=first && (!last || relative<(ruler.a+ruler.b)/2)?0:1
        }
        onPositionChanged: mouse=>{
            if (!pressed || handle<0) return
            const px=mouse.x-10
            if (px<0 || px>ruler.view) ruler.origin=ruler.clamp(ruler.origin+(px<0?-1:1)*ruler.span*.018)
            let t=ruler.ms(px)
            if (!(mouse.modifiers&Qt.AltModifier)) {
                for (const mark of deck.marks) if (Math.abs(px-ruler.tx(mark.time))<6) { t=mark.time; break }
            }
            if (handle===0) deck.range(Math.min(deck.end-50,t),deck.end)
            else deck.range(deck.begin,Math.max(deck.begin+50,t))
            deck.seek(handle===0?deck.begin:Math.max(deck.begin,deck.end-1))
        }
        onReleased: { deck.finishSeek(); deck.settle(); handle=-1 }
        onCanceled: { deck.finishSeek(); deck.settle(); handle=-1 }
    }
    Repeater {
        model: deck.marks
        Item {
            id: flag; objectName: "editorMark-"+modelData.time
            required property var modelData
            readonly property real t: ruler.tx(modelData.time)
            visible: t>=0 && t<=ruler.view
            x: ruler.leftEdge+t-9; y: 29; z: 3; width: 18; height: 18
            Glyph { anchors.centerIn: parent; name: "flagfill"; d: ui.selectedMark===flag.modelData.time?19:14; tone: ink.gold }
            Hit { tip: ink.tip(flag.modelData.label||qsTr("Signet"),"flag",ed.tc(flag.modelData.time))
                  onClicked: ui.selectMark(flag.modelData.time); onDoubleClicked: { ui.selectMark(flag.modelData.time); ed.tab=3 } }
        }
    }
    Item {
        visible: ruler.cursor>=0 && ruler.cursor<=ruler.view
        x: ruler.leftEdge+ruler.cursor; y: 30; height: ruler.extent+16
        Rectangle { x: -1; y: 8; width: 2; height: parent.height-8; color: "white" }
        Rectangle { x: -6; width: 12; height: 8; color: "white"; radius: 1 }
        Rectangle { x: -4; y: 3; width: 8; height: 8; color: "white"; rotation: 45 }
        Badge { visible: trim.handle>=0 || scrub.pressed; cy: -28; x: -width/2; text: ed.tc(deck.position); tone: ink.text; color: ink.pan }
    }
    Rectangle {
        x: ruler.leftEdge; y: ruler.height-12; width: ruler.view; height: 5; radius: 3; color: ink.line; visible: ruler.zoom>1
        Rectangle { x: parent.width*ruler.origin/ruler.length; width: parent.width/ruler.zoom; height: 5; radius: 3; color: ink.accent }
        MouseArea {
            id: pan; anchors.fill: parent; anchors.margins: -5; cursorShape: Qt.SizeHorCursor
            function move(x) { ruler.origin=ruler.clamp((x-5)*ruler.length/ruler.view-ruler.span/2) }
            onPressed: mouse=>move(mouse.x)
            onPositionChanged: mouse=>{ if (pressed) move(mouse.x) }
        }
    }
}
