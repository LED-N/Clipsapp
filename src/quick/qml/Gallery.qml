import QtQuick

Item {
    id: page
    objectName: "gallery"
    property bool batch: false
    readonly property int count: shots.selection.length
    readonly property bool multiple: count>1 || (batch && count===0)
    readonly property bool grid: shots.grid
    readonly property var media: shots.single
    readonly property var info: media ? media.details : ({})
    readonly property real rightWidth: grid?366:Math.min(532,width*.36)
    readonly property real rightX: width-rightWidth-(grid?35:39)
    readonly property real bottomInset: multiple?274:0
    readonly property var dates: [qsTr("Toutes dates"),qsTr("Aujourd’hui"),qsTr("Hier"),qsTr("7 derniers jours"),qsTr("30 derniers jours")]
    readonly property var dateKeys: ["all","today","yesterday","week","month"]
    property bool initial: true
    function remember() { if (grid) pictures.remember(); else memory.remember() }
    function first() {
        if (initial && shots.loaded && shots.count) {
            initial=false
            if (!count) shots.select(shots.at(0).path)
        }
    }
    function dismissSelection() { batch=false; shots.clear() }
    function command(action) {
        const paths=shots.selection
        if (action==="clear") { dismissSelection(); return }
        if (action==="batch") { batch=true; return }
        if (!count) return
        if (action==="trash") { studio.trashFiles(paths); return }
        if (action==="recycle" || action==="permanent") { studio.trashFiles(paths,action==="permanent"); return }
        else if (action==="classify" || action==="rename") ui.files(action)
        else if (action==="open" && count===1) ui.go(4)
        else if (action==="play" && count===1) ui.viewMedia(true)
        else if (action==="folder") studio.reveal(paths[0])
        else if (action==="copy") studio.copy(paths,count===1)
        else if (action==="protect") studio.protect(paths,shots.selectedInfo.locked!==count)
        else if (action==="favorite") studio.favorite(paths,shots.selectedInfo.stars!==count)
    }
    function more(owner,point) {
        const items=[
            {text:qsTr("Annoter et recadrer"),icon:"edit",key:qsTr("Entrée"),id:"open",disabled:count!==1},
            {text:qsTr("Plein écran"),icon:"expand",key:qsTr("Espace"),id:"play",disabled:count!==1},
            {text:qsTr("Copier"),icon:"copy",key:"Ctrl + C",id:"copy"},
            {text:qsTr("Renommer"),icon:"editclip",key:"F2",id:"rename",disabled:count!==1},
            {text:qsTr("Classer"),icon:"tag",id:"classify"},
            {text:qsTr("Afficher dans le dossier"),icon:"open",id:"folder"},
            {text:shots.selectedInfo.locked===count?qsTr("Déprotéger"):qsTr("Protéger"),icon:"lock",id:"protect"},
            {text:qsTr("Mettre à la corbeille"),icon:"trash",key:ui.permanentDelete?"":qsTr("Suppr"),id:"recycle",disabled:shots.selectedInfo.locked===count},
            {text:qsTr("Supprimer définitivement"),icon:"trash",key:ui.permanentDelete?qsTr("Suppr"):qsTr("Maj + Suppr"),danger:true,id:"permanent",disabled:shots.selectedInfo.locked===count}
        ]
        ui.menu(owner,items,i=>command(items[i].id),343,point)
    }
    Component.onCompleted: Qt.callLater(first)
    Connections { target: shots; function onChanged() { Qt.callLater(page.first) } }
    Txt { x: 30; cy: 75; text: qsTr("Captures"); px: 34; weight: 700 }
    Btn { x: page.width-(page.grid?565:558); cy: page.grid?75:77; width: page.grid?213:196; icon: "monitor"; text: qsTr("Écran ou fenêtre")
          tip: ink.captureTip(3,qsTr("Capturer l’écran ou la fenêtre"),"monitor",studio.options.screenshots.hotkey,qsTr("La source se règle dans Capture et replay.")); onClicked: studio.takeShot() }
    Btn { x: page.width-(page.grid?340:349); cy: page.grid?75:77; width: page.grid?210:208; icon: "scan"; variant: 1; text: qsTr("Capturer une zone")
          tip: ink.captureTip(4,text,icon,studio.options.screenshots.regionHotkey,qsTr("Dessinez une zone sur l’écran sous le pointeur.")); onClicked: studio.region() }
    Btn { x: page.width-83; cy: 75; height: 36; visible: page.grid; icon: "open"; tip: qsTr("Dossier des captures"); onClicked: studio.reveal(studio.disk.shots||studio.library) }
    Btn {
        id: dateFilter; x: 30; cy: page.grid?141:151; width: page.grid?167:139; alignLeft: true; caret: true
        variant: !page.grid && shots.starsOnly ? 2 : 0
        text: !page.grid && shots.starsOnly ? qsTr("Favoris") : !page.grid && shots.filter==="all" ? qsTr("Par date") : page.dates[Math.max(0,page.dateKeys.indexOf(shots.filter))]
        tip: ink.tip(qsTr("Période et tri"),"yesterday")
        onClicked: {
            const choices=page.dates.map((s,i)=>({text:s,checked:shots.filter===page.dateKeys[i]}))
            if (!page.grid) choices.push({text:qsTr("Favoris uniquement"),checked:shots.starsOnly,icon:"star"})
            choices.push({text:qsTr("Trier les captures…"),icon:"sort",key:"›"})
            ui.menu(dateFilter,choices,i=>{
                if (i<page.dateKeys.length) { shots.show(page.dateKeys[i],shots.summary.game); return }
                if (!page.grid && i===page.dateKeys.length) { shots.starsOnly=!shots.starsOnly; return }
                const modes=[0,1,2,4]
                const labels=[qsTr("Date de capture"),qsTr("Nom"),qsTr("Taille"),qsTr("Jeu")]
                const items=labels.map((t,j)=>({text:t,checked:shots.sortKey===modes[j]}))
                items.push({text:shots.descending?qsTr("Ordre croissant"):qsTr("Ordre décroissant"),icon:shots.descending?"sortup":"sort"})
                ui.menu(dateFilter,items,j=>{ if (j===4) shots.sortBy(shots.sortKey,!shots.descending); else shots.sortBy(modes[j],j===0||j===2) },236,null,qsTr("Trier par"))
            },238)
        }
    }
    Btn {
        id: games; x: page.grid?209:188; cy: dateFilter.cy; width: page.grid?177:212; alignLeft: true; caret: true
        text: shots.summary.game||qsTr("Tous les jeux")
        onClicked: {
            const names=[qsTr("Tous les jeux")].concat(shots.games.map(g=>g.name))
            ui.menu(games,names.map(s=>({text:s,checked:s===games.text})),i=>shots.show(shots.filter,i?names[i]:""),235)
        }
    }
    Entry {
        id: filter
        visible: !page.grid
        x: 423; cy: dateFilter.cy; width: Math.max(177,page.rightX-x-32); height: 40
        icon: "search"; placeholder: qsTr("Rechercher"); text: shots.query
        tip: ink.tip(qsTr("Rechercher dans les captures"),"search","Ctrl + F")
        onEdited: value=>shots.query=value
        onAccepted: ui.forceActiveFocus()
        handlesEscape: true
        onCancelled: { shots.query=""; ui.forceActiveFocus() }
    }
    Btn { visible: page.grid; x: games.x+games.width+16; cy: dateFilter.cy; width: 132; text: qsTr("Favoris"); icon: shots.starsOnly?"starfill":"star"; variant: shots.starsOnly?2:0; onClicked: shots.starsOnly=!shots.starsOnly }
    Segment {
        x: page.grid?page.rightX-119:page.width-130; cy: page.grid?141:77; width: 91; color: ink.pan
        icons: ["apps","list"]; tips: [qsTr("Afficher en grandes icônes"),ink.tip(qsTr("Affichage"),"","","",[[qsTr("Grandes vignettes"),qsTr("Reconnaître le fichier à son image.")],[qsTr("Liste"),qsTr("Voir les détails de chaque fichier.")]])]; current: page.grid?0:1; onPicked: i=>shots.grid=i===0
    }
    MediaRows {
        id: pictures; visible: page.grid
        x: 24; y: 187; width: page.rightX-49; height: page.height-y-(page.multiple?page.bottomInset:175)
        shelf: shots; photos: true; multi: page.batch
        onOpen: media=>{ shots.select(media.path); page.command("open") }
        onActions: (media,owner,pt)=>page.more(owner,pt)
    }
    ResultsMotion { id: motion; shelf: shots; view: list }
    ListView {
        id: list; visible: !page.grid
        transform: motion.offset
        x: 30; y: 193; width: page.rightX-62; height: page.height-y-page.bottomInset-32
        clip: true; boundsBehavior: Flickable.StopAtBounds; model: page.grid?null:shots; reuseItems: true
        delegate: Item {
            id: row
            ListView.onPooled: visible=false
            ListView.onReused: visible=true
            required property var cells
            property var entry: cells[0]
            property var info: entry?entry.details:({})
            property bool selected: !!entry && entry.selected
            width: list.width; height: 79
            Rectangle { width: parent.width; height: 75; radius: 11; color: row.selected?ink.tint:tap.hover?ink.hover:"transparent" }
            Hairline { y: 77; width: parent.width }
            Preview { x: 13; y: 10; width: 100; height: 56; radius: 4; media: row.entry }
            Txt { x: 132; cy: 28; px: 16; text: row.info.name||""; weight: 600; width: parent.width-470 }
            Txt { x: 132; cy: 52; text: row.info.game||""; tone: ink.sub; px: 14; width: parent.width-470 }
            Txt { x: parent.width-313; cy: 38; px: 14; text: row.info.format||""; tone: ink.sub }
            Txt { x: parent.width-210; cy: 38; text: row.info.time||""; mono: true; tone: ink.sub }
            Txt { x: parent.width-145; cy: 38; text: ink.bytes(row.info.bytes||0); mono: true; tone: ink.sub }
            FileHit {
                id: tap
                shelf: shots
                entry: row.entry
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse=>{
                    if (mouse && dragged) return
                    ui.forceActiveFocus()
                    if (mouse && mouse.button===Qt.RightButton) {
                        if (!row.selected) shots.select(row.entry.path)
                        page.more(tap,Qt.point(mouse.x,mouse.y))
                    } else pictures.choose(row.entry,mouse,false)
                }
                onDoubleClicked: mouse=>{ if (mouse.button===Qt.LeftButton) { shots.select(row.entry.path); page.command("open") } }
            }
            Btn { x: parent.width-46; cy: 38; icon: row.info.favorite?"starfill":"star"; tone: row.info.favorite?ink.gold:ink.muted; variant: 3
                  tip: qsTr("Favoris"); onClicked: studio.favorite([row.entry.path],!row.info.favorite) }
        }

    }
    ScrollThumb { view: list }
    Item {
        visible: !page.grid && shots.loaded && shots.count===0
        x: list.x; y: list.y+47; width: list.width; height: 216
        Glyph { cx: parent.width/2; cy: 28; name: "image"; d: 38; tone: ink.muted }
        Txt { cy: 92; width: parent.width; horizontalAlignment: Text.AlignHCenter; px: 23; weight: 600
            text: shots.summary.total?qsTr("Aucun résultat"):qsTr("Aucune capture") }
        Btn { x: (parent.width-width)/2; cy: 161; icon: shots.summary.total?"x":"crop"; variant: 2
            text: shots.summary.total?qsTr("Effacer les filtres"):qsTr("Capturer une zone")
            onClicked: shots.summary.total?shots.resetFilters():studio.region() }
    }
    ScrollMemory { id: memory; view: list; shelf: shots }
    Panel {
        id: details
        visible: page.grid && !page.multiple
        x: page.rightX; y: 125; width: page.rightWidth; height: Math.max(646,page.height-y-81)
        Item {
            visible: !!page.media
            anchors.fill: parent
            RoundedImage {
                x: 17; y: 20; width: 332; height: 184; radius: 11
                source: page.info.imageUrl||""
                sourceSize.width: 720; cache: false
                Hit { tip: ink.tip(qsTr("Plein écran"),"expand",qsTr("Espace")); onClicked: page.command("play") }
            }
            Txt { x: 21; cy: 247; width: 322; text: page.info.name||""; px: 23; weight: 700 }
            GameBadge { cx: 33; cy: 292; name: page.info.game||""; logo: page.info.logo||"" }
            Txt { x: 55; cy: 292; width: 280; text: page.info.game||""; tone: ink.sub; weight: 600 }
            Repeater {
                model: ["clock","scan","imageout","folder"]
                Item {
                    required property int index
                    required property string modelData
                    x: 21; y: 337+index*Math.min(51,(details.height-531)/3); width: 324; height: 40
                    Glyph { name: parent.modelData; tone: ink.sub; cx: 9; cy: 20 }
                    Txt { x: 27; cy: 20; width: 292; elide: Text.ElideMiddle; tone: ink.sub
                        text: !page.media?"":[page.info.date+qsTr(" à ")+page.info.time,page.info.width+" × "+page.info.height+" px",page.info.format+"  ·  "+ink.bytes(page.info.bytes),studio.disk.shots||""][parent.index] }
                }
            }
            Btn { x: 21; cy: parent.height-129; width: 325; text: qsTr("Annoter et recadrer"); icon: "edit"; variant: 1; onClicked: page.command("open") }
            Btn { x: 21; cy: parent.height-68; width: 228; text: qsTr("Copier l’image"); icon: "copy"; onClicked: page.command("copy") }
            Btn { x: 259; cy: parent.height-68; height: 37; icon: "more"; tip: qsTr("Plus d’actions"); onClicked: page.more(this,null) }
            Btn { x: 301; cy: parent.height-68; height: 37; icon: page.info.locked?"lock":"trash"; tone: page.info.locked?ink.accent:ink.red
                  tip: page.info.locked?qsTr("Capture protégée"):ui.deleteTip; available: !page.info.locked; onClicked: page.command("trash") }
        }
        Txt { anchors.centerIn: parent; visible: !page.media; text: qsTr("Sélectionnez une capture"); tone: ink.sub }
    }
    Item {
        visible: !page.grid && !page.multiple && !!page.media
        x: page.rightX; y: 131; width: page.rightWidth; height: page.height-y
        RoundedImage { id: large; width: parent.width; height: width*.5625; sourceSize.width: 1050; cache: false; source: parent.visible?page.info.imageUrl||"":""
            Hit { tip: qsTr("Plein écran"); onClicked: page.command("play") } }
        Txt { cy: large.height+43; width: parent.width; text: page.info.name||""; weight: 700; px: 25 }
        Txt { cy: large.height+89; width: parent.width; text: page.media?page.info.game+"      ·      "+page.info.date+qsTr(" à ")+page.info.time:""; tone: ink.sub }
        Txt { cy: large.height+134; text: page.media?page.info.width+" × "+page.info.height+" px     /     "+ink.bytes(page.info.bytes):""; tone: ink.accent; mono: true; weight: 600 }
        Btn { cy: large.height+222; height: 48; width: parent.width-175; icon: "editclip"; text: qsTr("Annoter et recadrer"); variant: 1; onClicked: page.command("open") }
        Btn { x: parent.width-156; cy: large.height+222; height: 48; width: 156; icon: "copy"; text: qsTr("Copier"); onClicked: page.command("copy") }
        Btn { cy: parent.height-110; width: 191; icon: "open"; text: qsTr("Voir le dossier"); onClicked: page.command("folder") }
        Btn { x: parent.width-42; cy: parent.height-110; icon: "trash"; tone: ink.red; tip: ui.deleteTip; available: !page.info.locked; onClicked: page.command("trash") }
    }
    Btn { visible: page.grid && !page.multiple; x: 30; cy: page.height-133; width: 178; icon: "pick"; text: qsTr("Tout sélectionner"); onClicked: shots.selectAll() }
    Txt { visible: page.grid && !page.multiple; x: page.rightX-width-28; cy: page.height-133; text: shots.count+(shots.count===1?" image":" images")+"   /   "+ink.bytes(shots.summary.bytes); mono: true; tone: ink.sub }
    BatchBar {
        visible: page.multiple; x: 0; y: page.height-height; width: page.width; shelf: shots; photos: true
        onAction: name=>page.command(name)
        onVisibleChanged: if (visible) enter.restart()
        NumberAnimation { id: enter; target: parent; property: "opacity"; from: 0; to: 1; duration: ink.ms(180) }
    }
}
