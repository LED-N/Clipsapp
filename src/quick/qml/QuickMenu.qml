import QtQuick

Item {
    id: overlay
    anchors.fill: parent
    visible: false
    property var items: []
    readonly property bool searchable: typeof items==="function"
    readonly property var choices: {
        if (!searchable) return items
        const term=search.text.trim().toLowerCase()
        const entries=lastItems
        return term?entries.filter(e=>e.text.toLowerCase().includes(term) || e.id.toLowerCase().includes(term)):entries
    }
    function refreshRows() {
        if (!visible || !searchable) return
        const offset=list.contentY
        const previous=choices[active]?.id
        const latest=items()
        if (latest.length===lastItems.length && latest.every((e,i)=>e.id===lastItems[i].id && e.text===lastItems[i].text)) return
        lastItems=latest
        active=choices.findIndex(e=>e.id===previous)
        Qt.callLater(()=>{ if (visible && searchable) list.contentY=Math.max(0,Math.min(offset,list.contentHeight-list.height)) })
    }
    property var lastItems: []
    property var callback
    property int active: -1
    property var previousFocus
    property real rowHeight: 40
    property string heading: ""
    function open(owner,entries,choose,w,point,title) {
        heading=title||""
        ui.unhint()
        const pt=owner.mapToItem(overlay,point?point.x:0,point?point.y:owner.height)
        const above=owner.mapToItem(overlay,0,point?point.y:0)
        search.text=""; items=entries; lastItems=searchable?items():[]; callback=choose; active=-1
        box.width=w
        box.x=Math.max(12,Math.min(pt.x,width-w-12))
        box.y=Math.max(12,pt.y+box.height+10>height?above.y-box.height-6:pt.y+6)
        list.contentY=0
        previousFocus=studio.activeFocusItem
        visible=true; forceActiveFocus(); intro.restart()
        if (searchable) search.edit()
    }
    function dismiss() {
        if (!visible) return
        ui.unhint()
        visible=false
        if (previousFocus && previousFocus.visible) previousFocus.forceActiveFocus()
        else ui.forceActiveFocus()
        callback=null; items=[]; lastItems=[]; previousFocus=null
    }
    function pick(i) {
        if (i<0 || !choices[i] || choices[i].disabled) return
        const fn=callback, value=searchable?choices[i]:i
        dismiss()
        if (fn) fn(value)
    }
    Keys.onEscapePressed: dismiss()
    function step(direction) {
        let row=active<0?(direction<0?0:-1):active
        for (let i=0;i<choices.length;i++) {
            row=(row+direction+choices.length)%choices.length
            if (choices[row].disabled) continue
            active=row
            list.positionViewAtIndex(row,ListView.Contain)
            return
        }
    }
    Keys.onUpPressed: step(-1)
    Keys.onDownPressed: step(1)
    Keys.onTabPressed: step(1)
    Keys.onBacktabPressed: step(-1)
    Keys.onPressed: event=>{
        if (event.key!==Qt.Key_Home && event.key!==Qt.Key_End) return
        event.accepted=true
        active=-1; step(event.key===Qt.Key_Home?1:-1)
    }
    Keys.onEnterPressed: pick(active)
    Keys.onReturnPressed: pick(active)
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onPressed: overlay.dismiss(); onWheel: wheel=>wheel.accepted=true }
    Panel {
        id: box
        objectName: "menu"
        fill: ink.mix(ink.bg,ink.text,.077)
        border.color: ink.mix(ink.bg,ink.text,.18)
        radius: 14
        height: overlay.searchable?Math.min(460,overlay.height*.46):Math.min(overlay.height*.59,overlay.rowHeight*overlay.choices.length+16+(overlay.heading?32:0))
        Entry {
            id: search; objectName: "processSearch"; visible: overlay.searchable
            x: 10; cy: 31; width: box.width-20; icon: "search"; placeholder: qsTr("Rechercher une application…")
            handlesEscape: true; onCancelled: overlay.dismiss()
            onEdited: { overlay.active=-1; list.positionViewAtBeginning() }
            onAccepted: overlay.pick(Math.max(0,overlay.active))
        }
        Connections { target: prefs; function onCatalogChanged() { if (overlay.searchable) Qt.callLater(overlay.refreshRows) } }
        Txt { visible: overlay.searchable && !overlay.choices.length; x: 20; cy: 93; tone: ink.muted
              text: prefs.discovering?qsTr("Actualisation…"):qsTr("Aucune application trouvée") }
        Txt { x: 19; cy: 23; small: true; width: box.width-38; text: overlay.heading }
        transformOrigin: Item.Top
        transform: Translate { id: drop }
        ParallelAnimation {
            id: intro
            NumberAnimation { target: drop; property: "y"; from: ink.travel(9); to: 0; duration: ink.ms(160); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: box; property: "scale"; from: 1-ink.travel(.021); to: 1; duration: ink.ms(160); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: box; property: "opacity"; from: ink.animate?0:1; to: 1; duration: ink.ms(135) }
        }
        ListView {
            id: list
            anchors.fill: parent; anchors.margins: 8; anchors.topMargin: overlay.searchable?60:overlay.heading?40:8; clip: true
            boundsBehavior: Flickable.StopAtBounds
            boundsMovement: Flickable.StopAtBounds
            pixelAligned: true
            model: overlay.choices
            delegate: Rectangle {
                id: row
                objectName: "option"+index
                required property var modelData
                required property int index
                property var entry: typeof modelData==="string"?{text:modelData}:modelData
                property color tone: entry.danger?ink.red:entry.checked?ink.accent:ink.text
                width: list.width
                height: overlay.rowHeight
                radius: 8
                opacity: entry.disabled?.45:1
                color: tap.hover||overlay.active===index?ink.hover:entry.checked?ink.tint:"transparent"
                Behavior on color { ColorAnimation { duration: ink.ms(95) } }
                Rectangle { visible: !!row.entry.dot; x: 13; y: 15; width: 10; height: 10; radius: 5; color: row.entry.dot||"transparent" }
                Glyph { name: row.entry.icon||""; tone: row.tone; cx: 20; cy: 20; d: 17 }
                Txt {
                    x: row.entry.icon||row.entry.dot?40:12; cy: 20; tone: row.tone
                    text: row.entry.text||""; weight: row.entry.checked?600:400
                    width: row.width-x-(row.entry.checked?37:key.width+22)
                }
                Txt { id: key; x: row.width-width-11; cy: 20; visible: !row.entry.checked; text: row.entry.key||""; px: 13; tone: ink.muted }
                Glyph { visible: !!row.entry.checked; name: "check"; tone: ink.accent; cx: row.width-21; cy: 20; d: 16 }
                Hit { id: tap; tip: row.entry.tip||""; onClicked: overlay.pick(row.index) }
            }
        }
        ScrollThumb { view: list }
    }
}
