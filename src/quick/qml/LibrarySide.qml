import QtQuick

SideBase {
    id: side
    readonly property var labels: ({"all":qsTr("Tous les clips"),"yesterday":qsTr("Hier"),"favorites":qsTr("Favoris"),"drafts":qsTr("Brouillons")})
    readonly property var icons: ({"all":"film","yesterday":"yesterday","favorites":"star","drafts":"draft"})
    readonly property var totals: ({"all":clips.counts[0],"yesterday":clips.counts[1],"favorites":clips.counts[2],"drafts":clips.counts[4]})
    function ordered(keys,order) {
        const available=new Set(keys)
        const first=order.filter(k=>available.delete(k))
        return first.concat(keys.filter(k=>available.has(k)))
    }
    readonly property var shortcuts: ordered(["all","yesterday","favorites","drafts"],studio.options.shortcutOrder||[])
    readonly property var category: shortcuts.filter(k=>k==="all" || k==="favorites" || totals[k]>0)
    readonly property var gameEntries: {
        const list=clips.games
        const order=studio.options.gameOrder||[]
        if (!order.length) return list
        const byName=new Map(list.map(g=>[g.name,g]))
        return ordered(list.map(g=>g.name),order).map(k=>byName.get(k))
    }
    readonly property int active: category.indexOf(clips.filter)
    readonly property int gameRow: clips.summary.game ? gameEntries.findIndex(g=>g.name===clips.summary.game) : -1
    readonly property int shortcutTop: 68
    readonly property int shortcutStep: 46
    readonly property int gameStep: 49
    readonly property int ruleY: shortcutTop+shortcutStep*category.length+16
    property Item draggedRow: null
    function reorder(isGame,from,to) {
        const keys=isGame?gameEntries.map(g=>g.name):category
        if (from===to || from<0 || to<0 || from>=keys.length || to>=keys.length) return
        const all=isGame?keys.slice():shortcuts.slice()
        const moved=all.splice(all.indexOf(keys[from]),1)[0]
        all.splice(all.indexOf(keys[to])+(from<to?1:0),0,moved)
        studio.orderLibrary(isGame,all)
    }
    component MoveRow: Hit {
        id: mover
        required property int rowIndex
        property bool gameList: false
        property real origin
        property real pointer
        property int destination: -1
        property bool moving: false
        signal chosen(var mouse)
        preventStealing: true
        cursorShape: pressed && moving?Qt.ClosedHandCursor:Qt.PointingHandCursor
        function updateTarget() {
            const row=gameList?Math.floor((pointer+games.contentY-games.originY)/side.gameStep):Math.floor(pointer/side.shortcutStep)
            destination=Math.max(0,Math.min(row,(gameList?games.count:side.category.length)-1))
        }
        onPressed: mouse=>{
            moving=false; destination=-1
            origin=mapToItem(gameList?games:side,0,mouse.y).y
        }
        onPositionChanged: mouse=>{
            if (!(pressedButtons&Qt.LeftButton)) return
            const y=mapToItem(gameList?games:side,0,mouse.y).y
            if (!moving) {
                if (Math.abs(y-origin)<6) return
                moving=true
                side.draggedRow=mover
            }
            pointer=y-(gameList?0:side.shortcutTop); updateTarget()
        }
        onReleased: {
            if (moving) {
                const isGame=gameList, from=rowIndex, to=destination
                Qt.callLater(()=>side.reorder(isGame,from,to))
            }
            side.draggedRow=null; destination=-1
        }
        onCanceled: { side.draggedRow=null; moving=false; destination=-1 }
        onClicked: mouse=>{ if (!mouse || !moving) chosen(mouse) }
        Keys.onPressed: event=>{
            if (!(event.modifiers&Qt.AltModifier) || (event.key!==Qt.Key_Up && event.key!==Qt.Key_Down)) return
            event.accepted=true
            side.reorder(gameList,rowIndex,rowIndex+(event.key===Qt.Key_Up?-1:1))
        }
        Timer {
            interval: 35; repeat: true
            running: mover.gameList && mover.pressed && mover.moving && (mover.pointer<22 || mover.pointer>games.height-22)
            onTriggered: {
                games.contentY=games.originY+Math.max(0,Math.min(games.contentHeight-games.height,games.contentY-games.originY+(mover.pointer<22?-9:9)))
                mover.updateTarget()
            }
        }
    }
    // Draw once, above the list's clip. A delegate's negative offset would
    // hide the first insertion line and any edge that is partly scrolled.
    Rectangle {
        objectName: "library-insertion"
        readonly property int from: side.draggedRow?.rowIndex ?? -1
        readonly property int to: side.draggedRow?.destination ?? -1
        readonly property int boundary: to+(to>from?1:0)
        readonly property bool inGames: !!side.draggedRow?.gameList
        visible: to>=0 && to!==from
        z: 4; height: 3; radius: 1.5; color: ink.accent
        x: games.x; width: games.width-(inGames && games.contentHeight>games.height?12:0)
        y: inGames ? games.y+Math.max(0,Math.min(games.height,games.originY-games.contentY+boundary*side.gameStep))-height/2
                   : side.shortcutTop+boundary*side.shortcutStep-2-height/2
    }
    signal classify()
    function pick(name,game="") {
        clips.show(name,game)
    }
    function iconMenu(owner,entry,pt) {
        const name=entry.name
        const options=[{text:qsTr("Voir les clips"),icon:"clips"},{text:qsTr("Choisir une icône…"),icon:"image"}]
        if ((entry.logo||"").startsWith("file:")) options.push({text:qsTr("Rétablir l’icône"),icon:"reset"})
        ui.menu(owner,options,index=>{
            if (!index) clips.show("game",name)
            else studio.chooseGameLogo(name,index===2)
        },259,pt,name)
    }
    Txt { x: 28; cy: 40; small: true; text: qsTr("Bibliothèque") }
    SlidingFill {
        x: 15; width: 219; height: 42; radius: 11
        target: side.active>=0 && !clips.summary.game ? side.shortcutTop+side.active*side.shortcutStep : -1
    }
    Repeater {
        model: side.category.length
        delegate: Item {
            id: row; objectName: "shortcut-"+modelData
            readonly property string modelData: side.category[index]||""
            required property int index
            readonly property bool chosen: side.active===index && !clips.summary.game
            x: 15; y: side.shortcutTop+side.shortcutStep*index; width: 219; height: 42
            Rectangle { anchors.fill: parent; radius: 11; color: ink.text; opacity: tap.hover?.043:0; Behavior on opacity { NumberAnimation { duration: ink.ms(120) } } }
            Glyph { cx: 24; cy: 21; d: 18; name: side.icons[row.modelData]; tone: row.chosen?ink.accent:ink.sub }
            Txt { x: 42; cy: 21; text: side.labels[row.modelData]; weight: 600; tone: row.chosen?ink.accent:ink.sub }
            Txt { cy: 21; x: 199-width; text: side.totals[row.modelData]||"0"; px: 14; weight: 600; tone: row.chosen?ink.accent:ink.muted }
            MoveRow { id: tap; rowIndex: row.index; accessible: side.labels[row.modelData]
                tip: ink.tip(accessible,side.icons[row.modelData],"Alt + ↑ / ↓",qsTr("Faites glisser ce raccourci pour le déplacer."))
                onChosen: side.pick(row.modelData) }
        }
    }
    Hairline { x: 28; y: side.ruleY; width: 195 }
    Txt { x: 28; cy: side.ruleY+35; text: qsTr("Par jeu"); small: true }
    ListView {
        id: games
        objectName: "game-list"
        currentIndex: side.gameRow
        highlightMoveDuration: 0
        function revealGame() {
            if (side.gameRow>=0 && side.gameRow<count) positionViewAtIndex(side.gameRow,ListView.Contain)
        }
        Component.onCompleted: Qt.callLater(revealGame)
        onCountChanged: if (count) Qt.callLater(revealGame)
        x: 15; y: side.ruleY+57; width: 219; height: Math.max(50,Math.min(contentHeight,side.height-y-254))
        // Changing the row order must not reset the view to the first game.
        model: side.gameEntries.length
        clip: true; boundsBehavior: Flickable.StopAtBounds
        // The highlight lives in the same coordinate system as the items.
        // Scrolling only moves their common parent, never the animation target.
        SlidingFill {
            objectName: "game-highlight"
            parent: games.contentItem
            z: -1; height: 44; width: games.width; radius: 11
            target: games.currentItem && side.gameRow>=0 ? games.currentItem.y+2 : -1
        }
        delegate: Item {
            id: game
            required property int index
            readonly property var modelData: side.gameEntries[index]||{name:"",logo:"",count:0}
            objectName: "game-"+modelData.name
            property bool selected: clips.summary.game===modelData.name
            height: side.gameStep; width: 219
            Rectangle {
                y: 2; width: parent.width; height: 44; radius: 11
                color: tap.hover && !game.selected ? ink.alpha(ink.text,.042) : "transparent"
                Behavior on color { ColorAnimation { duration: ink.ms(140) } }
            }
            GameBadge { name: game.modelData.name; logo: game.modelData.logo; d: 28; cx: 27; cy: 25 }
            Txt { id: label; x: 53; cy: 25; text: game.modelData.name; width: Math.min(134,139-total.width)
                maximumLineCount: 2; wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                lineHeight: 18; lineHeightMode: Text.FixedHeight
                tone: game.selected?ink.accent:ink.text; weight: 600
            }
            Txt { id: total; x: 199-width; cy: 25; text: game.modelData.count; px: 14; weight: 600; tone: game.selected?ink.accent:ink.muted }
            MoveRow {
                id: tap; accessible: label.text; rowIndex: game.index; gameList: true
                tip: ink.tip(label.text,"pad","",qsTr("Glissez pour déplacer ce jeu. Clic droit pour personnaliser l’icône."))
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onChosen: mouse=>{
                    if (mouse && mouse.button===Qt.RightButton) side.iconMenu(tap,game.modelData,Qt.point(mouse.x,mouse.y))
                    else side.pick("game",game.modelData.name)
                }
            }
        }
        ScrollThumb { objectName: "games-scroll"; view: games }
    }
    Btn {
        x: 26; cy: games.y+games.height+45; width: 198
        text: qsTr("Classer les clips"); icon: "tag"
        objectName: "classify-clips"
        tip: ink.tip(text,icon,"",qsTr("Rangez les fichiers sélectionnés dans le dossier du jeu."))
        onClicked: side.classify()
    }
    Item {
        x: 27; y: side.height-154; width: 196; height: 154
        Hairline { width: 196 }
        Txt { cy: 33; text: qsTr("Dossier actif"); small: true }
        Glyph { cx: 9; cy: 67; name: "folder"; tone: ink.text }
        Txt { x: 27; cy: 67; weight: 600; width: 169; text: studio.library; elide: Text.ElideMiddle }
        Rectangle {
            y: 93; width: 188; height: 4; radius: 2; color: ink.border
            Rectangle { width: parent.width*(studio.disk.used||0); height: 4; radius: 2; color: ink.accent }
            Rectangle { x: parent.width*(studio.disk.used||0)-7; y: -5; width: 14; height: 14; radius: 7; color: ink.accent; border.width: 1.5; border.color: ink.soft }
        }
        Txt { cy: 118; text: (studio.disk.free||"—")+qsTr(" disponibles"); px: 13; tone: ink.sub }
        Hit { tip: ink.tip(qsTr("Bibliothèque locale"),"folder","",studio.library); onClicked: ui.go(6,4) }
    }
}
