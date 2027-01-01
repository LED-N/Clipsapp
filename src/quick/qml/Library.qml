import QtQuick

Item {
    id: page
    objectName: "library"
    readonly property bool empty: clips.loaded && clips.summary.total===0
    property bool batch: false
    readonly property int count: clips.selection.length
    readonly property bool multiple: count>1 || (batch && count===0)
    readonly property bool hasPanel: count>0 || batch
    property var lastMedia: clips.single
    function remember() { rows.remember() }
    readonly property var sortChoices: [qsTr("Date de capture"),qsTr("Nom"),qsTr("Taille"),qsTr("Durée"),qsTr("Jeu")]
    readonly property var periods: [qsTr("Toutes les dates"),qsTr("Aujourd’hui"),qsTr("Hier"),qsTr("7 derniers jours"),qsTr("30 derniers jours")]
    function choosePeriod(owner) {
        const selected=clips.filter==="yesterday"?2:clips.period
        ui.menu(owner,periods.map((t,i)=>({text:t,checked:i===selected})),i=>clips.period=i,226,null,qsTr("Période"))
    }
    readonly property int mode: !hasPanel ? 0 : multiple ? 2 : ui.collapsed ? 3 : 1
    property int oldMode: 0
    onModeChanged: {
        if (mode===1) {
            review.inset=ink.travel(oldMode===2?-15:25)
            reviewEntry.restart()
        }
        if (mode===2) batchEntry.restart()
        oldMode=mode
    }
    function dismissSelection() { batch=false; clips.clear() }
    function edit(origin) {
        if (!clips.single) return
        deck.pause()
        if (ink.travel(1) && origin && origin.visible) {
            const from=origin.mapToItem(page,0,0)
            ui.movieOrigin=Qt.rect(from.x,from.y,origin.width,origin.height)
        }
        ui.go(3)
    }
    function command(action) {
        const paths=clips.selection
        if (empty) return
        if (action==="clear") { dismissSelection(); return }
        if (action==="all") { clips.selectAll(); return }
        if (action==="batch") { batch=true; return }
        if (action==="classify" && !count) { batch=true; studio.notice(qsTr("Sélectionnez les clips à classer"),qsTr("Cliquez sur les clips ou utilisez Ctrl + A."),"tag"); return }
        if (!count) return
        if (action==="classify" || action==="rename") { ui.files(action); return }
        if (action==="trash") { studio.trashFiles(paths); return }
        if (action==="recycle" || action==="permanent") { studio.trashFiles(paths,action==="permanent"); return }
        if (action==="open") edit(review.picture)
        if (action==="marks") { deck.pause(); ui.go(3,5) }
        if (action==="full" && count===1) ui.viewMedia(false)
        if (action==="play" && count===1) { ui.collapsed=false; deck.toggle(false) }
        if (action==="preview") ui.collapsed=!ui.collapsed
        if (action==="folder") studio.reveal(paths[0])
        if (action==="copy") studio.copy(paths)
        if (action==="protect") studio.protect(paths,clips.selectedInfo.locked!==count)
        if (action==="favorite") studio.favorite(paths,clips.selectedInfo.stars!==count)
        if (action==="compress") ui.go(5)
        if (action==="publish") ui.openShare(paths)
    }
    function more(owner,point) {
        let options=[
            {text:qsTr("Montage"),icon:"editclip",key:qsTr("Entrée"),id:"open",disabled:count!==1},
            {text:qsTr("Sélection multiple"),icon:"pick",id:"batch"},
            {text:ui.collapsed?qsTr("Afficher l’aperçu"):qsTr("Masquer l’aperçu"),icon:"eye",key:"Ctrl + P",id:"preview",disabled:count!==1},
            {text:qsTr("Renommer"),icon:"edit",key:"F2",id:"rename",disabled:count!==1},
            {text:qsTr("Classer"),icon:"tag",id:"classify"},
            {text:qsTr("Partager…"),icon:"share",id:"publish"},
            {text:qsTr("Copier"),icon:"copy",key:"Ctrl + C",id:"copy"},
            {text:qsTr("Afficher dans le dossier"),icon:"open",id:"folder"},
            {text:clips.selectedInfo.stars===count?qsTr("Retirer des favoris"):qsTr("Ajouter aux favoris"),icon:"star",id:"favorite"},
            {text:qsTr("Mettre à la corbeille"),icon:"trash",key:ui.permanentDelete?"":qsTr("Suppr"),id:"recycle",disabled:clips.selectedInfo.locked===count},
            {text:qsTr("Supprimer définitivement"),icon:"trash",key:ui.permanentDelete?qsTr("Suppr"):qsTr("Maj + Suppr"),danger:true,id:"permanent",disabled:clips.selectedInfo.locked===count}
        ]
        ui.menu(owner,options,i=>command(options[i].id),343,point)
    }
    Loader { active: page.empty; anchors.fill: parent; source: "FirstClip.qml" }
    LibrarySide { visible: !page.empty; onClassify: page.command("classify") }
    Item {
        visible: !page.empty
        x: 285; width: parent.width-x-37; height: 92
        Txt { id: title; text: clips.summary.heading||qsTr("Tous les clips"); cy: 48; px: 34; weight: 700; width: Math.min(implicitWidth,Math.max(124,selectMode.x-187)) }
        Rectangle {
            id: totalBadge
            visible: x+width<selectMode.x-8
            x: title.width+24; y: 37; height: 26; width: total.width+20; color: clips.period?ink.tint:periodHit.hover?ink.hover:ink.pan; radius: 13
            Txt {
                id: total; anchors.centerIn: parent; px: 13; weight: 600; tone: clips.period?ink.accent:ink.sub
                text: (clips.period?page.periods[clips.period]+"  ·  ":"")+clips.count+" clip"+(clips.count===1?"":"s")+"  ·  "+clips.summary.size
            }
            Hit { id: periodHit; objectName: "dateBadge"; tip: ink.tip(qsTr("Filtrer par date"),"yesterday"); onClicked: page.choosePeriod(totalBadge) }
        }
        Btn {
            id: selectMode; x: parent.width-578; cy: 50; width: 169; text: page.batch||page.multiple?qsTr("Terminer"):qsTr("Sélection"); icon: "pick"
            variant: page.batch||page.multiple?2:0
            tip: ink.tip(qsTr("Sélection multiple"),"pick",qsTr("Ctrl + clic"),qsTr("Maj + clic sélectionne une série."))
            onClicked: { if (page.batch||page.multiple) page.dismissSelection(); else page.batch=true }
        }
        Btn {
            id: sort; x: parent.width-396; cy: 50; width: 190; text: page.sortChoices[clips.sortKey]; alignLeft: true; caret: true
            objectName: "sortClips"
            variant: clips.period?2:0
            tip: ink.tip(qsTr("Trier et filtrer"),"sort","",clips.period?qsTr("Période active · ")+page.periods[clips.period]:qsTr("Choisir un ordre de tri ou une période."))
            onClicked: {
                const choices=page.sortChoices.map((s,i)=>({text:s,checked:i===clips.sortKey}))
                choices.push({text:clips.period?page.periods[clips.period]:qsTr("Filtrer par date…"),icon:"yesterday",key:"›"})
                ui.menu(sort,choices,i=>{ if (i===page.sortChoices.length) page.choosePeriod(sort)
                                          else clips.sortBy(i,i===0||i===2||i===3) },226)
            }
        }
        Btn { x: parent.width-192; cy: 50; height: 36; icon: "sort"; angle: clips.descending?0:180; tip: clips.descending?qsTr("Ordre croissant"):qsTr("Ordre décroissant"); onClicked: clips.sortBy(clips.sortKey,!clips.descending) }
        Segment { x: parent.width-91; cy: 50; width: 91; color: ink.pan; icons: ["apps","list"]; tips: [qsTr("Afficher en grandes icônes"),ink.tip(qsTr("Affichage"),"","","",[[qsTr("Grandes vignettes"),qsTr("Reconnaître le fichier à son image.")],[qsTr("Liste"),qsTr("Voir les détails de chaque fichier.")]])]; current: clips.grid?0:1; onPicked: i=>clips.grid=i===0 }
    }
    MediaRows {
        id: rows; visible: !page.empty
        x: 279; y: 92; width: parent.width-x-31; height: parent.height-y-(page.mode===1?review.height:page.mode===2?273:page.mode===3?compact.height:0)
        shelf: clips; multi: page.batch
        onOpen: (media,origin)=>{ clips.select(media.path); page.edit(origin) }
        onActions: (media,owner,pt)=>page.more(owner,pt)
    }
    ReviewBar {
        id: review
        property real inset: 0
        x: 250; y: page.height-height+inset; width: page.width-250
        media: clips.single || (visible?page.lastMedia:null)
        opacity: page.mode===1?1:0; visible: opacity>0; enabled: page.mode===1
        Behavior on opacity { NumberAnimation { duration: ink.ms(page.mode===1?198:105); easing.type: Easing.OutCubic } }
        NumberAnimation { id: reviewEntry; target: review; property: "inset"; to: 0; duration: ink.ms(265); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        onAction: command=>page.command(command)
        onMore: owner=>page.more(owner,null)
    }
    Rectangle {
        id: compact
        objectName: "collapsedPreview"
        x: 250; y: page.height-height; width: page.width-250; height: 72
        color: ink.soft; enabled: page.mode===3
        opacity: enabled?1:0; visible: opacity>0
        Behavior on opacity { NumberAnimation { duration: ink.ms(147) } }
        Hairline { width: parent.width }
        Btn { x: 32; cy: 36; width: 202; text: qsTr("Afficher l’aperçu"); variant: 2; icon: "eye"; objectName: "showReview"
              tip: ink.tip(qsTr("Afficher l’aperçu"),"eye","Ctrl + P"); onClicked: ui.collapsed=false }
        Txt { x: 257; cy: 36; width: parent.width-960; text: clips.single?.details.name||""; weight: 600; px: 17 }
        Txt { x: parent.width-698; cy: 36; width: 89; tone: ink.sub; text: clips.single?.details.size||"" }
        Btn { x: parent.width-602; cy: 36; icon: clips.single?.details.favorite?"starfill":"star"; tone: clips.single?.details.favorite?ink.gold:ink.sub
              tip: clips.single?.details.favorite?qsTr("Retirer des favoris"):qsTr("Ajouter aux favoris"); onClicked: page.command("favorite") }
        Btn { x: parent.width-548; cy: 36; text: ui.deleteLabel; icon: "trash"; tip: ui.deleteTip; variant: 4; width: 135; available: !clips.single?.details.locked; onClicked: page.command("trash") }
        Btn { x: parent.width-400; cy: 36; text: qsTr("Partager"); icon: "share"; width: 136; onClicked: page.command("publish") }
        Btn { x: parent.width-248; cy: 36; text: qsTr("Montage"); icon: "editclip"; width: 146; variant: 1; onClicked: page.command("open") }
        Btn { x: parent.width-74; cy: 36; icon: "more"; variant: 3; tip: qsTr("Plus d’actions"); onClicked: page.more(this,null) }
    }
    BatchBar {
        id: selection
        objectName: "batch"
        property real inset: 0
        x: 250; y: page.height-height+inset; width: page.width-250
        opacity: page.mode===2?1:0; visible: opacity>0; enabled: page.mode===2
        Behavior on opacity { NumberAnimation { duration: ink.ms(page.mode===2?187:105); easing.type: Easing.OutCubic } }
        NumberAnimation { id: batchEntry; target: selection; property: "inset"; from: ink.travel(43); to: 0; duration: ink.ms(380); easing.type: Easing.BezierSpline; easing.bezierCurve: [0.2,.88,.25,1.22,1,1] }
        onAction: name=>page.command(name)
    }
    Connections {
        target: clips
        function onSelectionChanged() {
            if (clips.single) {
                page.lastMedia=clips.single
                Qt.callLater(()=>{ if (clips.single) rows.list.positionViewAtIndex(clips.rowOf(clips.single.path),ListView.Contain) })
            }
        }
    }
}
