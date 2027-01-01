import QtQuick

Item {
    id: ed
    objectName: "editor"
    property int tab: ui.detail>=0 && ui.detail<=4 ? ui.detail : 0
    property int quality: studio.options.editorLighten && ed.source.light?1:0
    property int previousVolume: 76
    // The movie itself moves from the clicked thumbnail to its final geometry.
    // Reuse its scene graph texture without a window snapshot or a second player.
    property rect initialBox
    readonly property bool fromLibrary: (initialBox.width>0 || ui.movieOrigin.width>0) && !notebook && ink.travel(1)>0
    property real reveal: 1
    property real lift: 1
    property real slide: 0
    Component.onCompleted: {
        if (ui.movieOrigin.width>0 && !notebook && ink.travel(1)) {
            initialBox=ui.movieOrigin
            ui.movieOrigin=Qt.rect(0,0,0,0)
            opening.start()
        }
    }
    NumberAnimation { id: opening; target: ed; property: "lift"; from: 0; to: 1; duration: 437; easing.type: Easing.BezierSpline; easing.bezierCurve: [.22,.75,.22,1,1,1] }
    ParallelAnimation {
        id: showTools
        NumberAnimation { target: ed; property: "reveal"; from: .065; to: 1; duration: 320; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        NumberAnimation { target: ed; property: "slide"; from: 27; to: 0; duration: 320; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
    }
    property bool largeCrop: false
    readonly property bool notebook: ui.detail===5
    readonly property bool reading: !ui.modal && !ui.fullscreen && !ui.typing && !ui.menuOpen && !largeCrop
    readonly property var qualities: [qsTr("Poids d’origine"),{text:qsTr("Allégé"),disabled:!ed.source.light,tip:ed.source.light?"":qsTr("Pour la vidéo H.264 ou HEVC")},qsTr("Qualité élevée")]
    readonly property bool available: deck.ready && !deck.editing.reducing
    readonly property var media: clips.item(deck.path)
    readonly property var source: deck.info
    readonly property var cut: deck.editing
    readonly property var audio: cut.tracks
    readonly property int n: audio.length
    readonly property color trim: deck.omit?ink.red:ink.accent
    readonly property real marginRight: width-40
    readonly property real bh: Math.max(432,Math.min(height-433,(width-70)*.425))
    readonly property real aside: Math.min(Math.max(487,(width-70)*.3736),640)
    readonly property real panelX: marginRight-aside
    readonly property bool keys: reading && !notebook
    readonly property var aspects: [16/9,4/3,1,9/16]
    readonly property rect crop: Qt.rect(cut.x,cut.y,cut.width,cut.height)
    readonly property int aspect: aspects.findIndex(v=>Math.abs(v-cut.width/Math.max(1,cut.height))<.006)
    readonly property bool included: deck.omit || (deck.position>=deck.begin && deck.position<deck.end)
    property bool kept: {
        if (!included) return false
        for (const gap of cut.cuts) if (deck.position>=gap.begin && deck.position<gap.end) return false
        return true
    }
    function zoom(factor) {
        if (!panels.item) panels.asynchronous=false
        if (panels.item) panels.item.changeZoom(factor)
    }
    function stepBack() {
        if (largeCrop) { largeCrop=false; return true }
        if (notebook) { deck.pause(); tab=3; ui.detail=3; return true }
        return false
    }
    function requestLeave(dest,sub) {
        // Finish a pending delegate before its creation context disappears
        // on a second shortcut or an automatic switch to the journal.
        if (panels.status===Loader.Loading) panels.asynchronous=false
        deck.pause()
        if (cut.reducing) {
            ui.confirm(qsTr("Arrêter la réduction du bruit ?"),qsTr("Le son n’a pas fini d’être traité. Le brouillon conservera les réglages déjà appliqués."),qsTr("Quitter", "leave"),()=>ui.go(dest,sub,true))
            return false
        }
        return true
    }
    function tc(ms) {
        // All precise editor labels use the nominal frame within a second.
        // Timestamps are already rounded to milliseconds (e.g. 33 ms at
        // 60 fps is frame 2). Rounding down again would repeat a number.
        ms=Math.max(0,Math.round(ms||0))
        const fps=Math.max(1,source.fps||60)
        const frame=Math.min(fps-1,Math.round((ms%1000)*fps/1000))
        return ink.clock(ms,false)+"."+String(frame).padStart(2,"0")
    }
    function seconds(ms) { return ms>=60000?ink.clock(ms,false):(Math.round(ms/10)/100).toString().replace(".",i18n.english?".":",")+" s" }
    function sound(i) {
        const key=(audio[i]?.name||"").toLowerCase()
        if (key.includes("jeu") || key.includes("game")) return "pad"
        if (key.includes("mic")) return "mic"
        if (key.includes("disc") || key.includes("chat")) return "phones"
        return "speaker"
    }
    function quiet() {
        if (deck.volume) { previousVolume=deck.volume; deck.volume=0 }
        else deck.volume=previousVolume
    }
    function mute(i) { deck.setTrack(i,"muted",!audio[i].muted) }
    function jump(ms) { deck.pause(); deck.seek(ms) }
    function playResult() {
        if (deck.playing) { deck.pause(); return }
        deck.seek(deck.omit?0:deck.begin)
        deck.toggle(true)
    }
    function locate(end) {
        deck.pause(); deck.settle()
        if (end) deck.range(Math.min(deck.begin,Math.max(0,deck.position-50)),deck.position)
        else deck.range(Math.min(deck.position,deck.duration-50),Math.max(deck.position+50,deck.end))
        deck.settle()
    }
    function pin(existing=null) {
        if (!deck.ready) return
        deck.pause()
        const time=existing?existing.time:deck.position
        const current=existing || deck.marks.find(mark=>mark.time===time)
        ui.openSheet("BookmarkPanel",{at:time,clock:tc(time),initial:current?.label||"",exists:!!current})
    }
    function adjust(value) {
        deck.settle()
        deck.setCrop(value.x,value.y,value.width,value.height)
        deck.settle()
    }
    function setScale(scale,aspect=0) {
        const w=source.width,h=source.height,a=aspect||cut.width/Math.max(1,cut.height)
        const cw=Math.min(w,h*a)*scale,ch=cw/a
        const x=aspect?w/2:cut.x+cut.width/2,y=aspect?h/2:cut.y+cut.height/2
        deck.setCrop(Math.max(0,Math.min(w-cw,x-cw/2)),Math.max(0,Math.min(h-ch,y-ch/2)),cw,ch)
    }
    function send(sharing) {
        if (!available) return
        deck.pause(); deck.flush()
        if (sharing) { if (!notebook) ui.detail=tab; ui.openShare([deck.path]) }
        else if (work.mode==="share" || work.mode==="local") ui.openSheet("JobPanel")
        else if (work.running) studio.notice(qsTr("Compression en cours"),qsTr("Attendez la fin du traitement ou annulez-le."),"clock")
        else ui.openSheet("ExportPanel",{quality:quality})
    }
    // Deep link from the changelog. Wait for the selected file's real
    // metadata and only open the options. Writing still needs confirmation.
    Timer {
        interval: 0
        running: ui.page===3 && ui.detail===6 && ed.available && !ui.modal
        onTriggered: {
            ui.detail=0
            ed.quality=0
            ed.send(false)
        }
    }
    function setOmit() {
        if (deck.omit) deck.commitCut()
        else {
            deck.setOmit(true)
            if (deck.omit) deck.around(deck.position,Math.min(deck.duration/5,2000))
        }
        tab=0
    }
    function trackMenu(owner,i) {
        const track=audio[i]
        const options=[
            {text:qsTr("Renommer la piste"),icon:"edit"},
            {text:qsTr("Monter"),icon:"up",disabled:i===0},
            {text:qsTr("Descendre"),icon:"down",disabled:i===n-1},
            {text:qsTr("Réduction normale"),checked:track.denoise===1,disabled:track.clean},
            {text:qsTr("Réduction forte"),checked:track.denoise===2,disabled:track.clean},
            {text:track.pending?qsTr("Annuler le traitement"):qsTr("Son d’origine"),disabled:!track.denoise && !track.pending},
            {text:qsTr("Retirer du montage"),icon:"trash",danger:true}
        ]
        ui.menu(owner,options,j=>{
            if (j===0) ui.openSheet("NamePanel",{title:qsTr("Renommer la piste"),value:track.name,label:qsTr("Nom dans ce montage"),limit:60,callback:name=>deck.setTrack(i,"name",name)})
            else if (j===1 || j===2) deck.setTrack(i,"move",i+(j===1?-1:1))
            else if (j===5 && track.pending) deck.setTrack(i,"cancel",0)
            else if (j<6) deck.setTrack(i,"denoise",j===5?0:j-2)
            else deck.setTrack(i,"remove",true)
        },265,null,track.name)
    }
    onTabChanged: if (tab===2 && deck.preview) deck.pause()
    onLargeCropChanged: if (largeCrop) deck.pause()
    Connections {
        target: deck
        function onSourceChanged() {
            if (!deck.path) Qt.callLater(()=>{ if (ui.page===3 && !deck.path && !ui.modal) ui.go(0) })
        }
    }
    Item {
        anchors.fill: parent; visible: !ed.largeCrop && !ed.notebook
        EditorMovie {
            id: movie
            z: 1
            x: 30+(ed.initialBox.x-30)*(1-ed.lift)
            y: 104+(ed.initialBox.y-104)*(1-ed.lift)
            width: ed.panelX-52; height: ed.bh
            opacity: Math.min(1,.85+.22*ed.lift)
            transform: Scale {
                xScale: ed.lift+(1-ed.lift)*ed.initialBox.width/Math.max(1,movie.width)
                yScale: ed.lift+(1-ed.lift)*ed.initialBox.height/Math.max(1,movie.height)
            }
        }
        // Keep the first render small. While the preview grows, let Qt
        // incubate the controls as a unit, then bring them in together.
        // Direct openings and reduced motion stay synchronous.
        Loader {
            id: panels
            anchors.fill: parent
            asynchronous: ed.fromLibrary
            visible: status===Loader.Ready
            onLoaded: if (ed.fromLibrary) showTools.start()
            sourceComponent: Item {
                function changeZoom(factor) {
                    if (factor===0) timeline.reset()
                    else timeline.change(factor)
                }
                Item {
                    id: bar
                    opacity: ed.reveal; x: 30+ed.slide; y: 29; height: 64; width: ed.marginRight-30
                    readonly property real unit: Math.min(1,(width-412)/644)
                    Btn { x: 0; cy: 32; icon: "chevleft"; tip: ink.tip(qsTr("Retour aux clips"),"back",qsTr("Échap"),qsTr("Les modifications sont conservées dans un brouillon.")); onClicked: ui.go(0) }
                    Txt { x: 61; cy: 19; width: qualityMenu.x-152; text: ed.source.name||qsTr("Montage", "workspace"); px: 25; weight: 700 }
                    Txt { x: 61; cy: 47; width: qualityMenu.x-152; text: (ed.source.game||qsTr("Bibliothèque"))+(deck.ready?"    ·    "+ed.source.height+"p    ·    "+ed.source.fps+qsTr(" i/s"):""); px: 14; tone: ink.muted; weight: 500 }
                    Btn { x: qualityMenu.x-75; cy: 32; icon: "info"; variant: ed.tab===4?2:0; tip: qsTr("Informations du fichier"); onClicked: ed.tab=ed.tab===4?0:4 }
                    Choice {
                        id: qualityMenu; x: bar.width-644*bar.unit; cy: 32; width: 193*bar.unit; height: 42
                        options: ed.qualities; current: ed.quality; menuWidth: 216; onPicked: i=>ed.quality=i
                    }
                    Btn { x: bar.width-434*bar.unit; cy: 32; width: 160*bar.unit; height: 45; text: qsTr("Partager"); icon: "share"; available: ed.available; onClicked: ed.send(true); tip: ink.tip(qsTr("Partager"),"share","",qsTr("Préparer une copie locale ou envoyer le clip en ligne.")) }
                    Btn { x: bar.width-259*bar.unit; cy: 32; width: 259*bar.unit; height: 45; text: qsTr("Exporter en local"); icon: "save"; variant: 1; available: ed.available; onClicked: ed.send(false); tip: ink.tip(qsTr("Exporter en local"),"export","Ctrl + E",qsTr("Choisir le format, la qualité et le dossier.")) }
                }
                EditorSide { opacity: ed.reveal; x: ed.panelX+ed.slide; y: 104; width: ed.aside; height: ed.bh }
                Item {
                    id: tools
                    opacity: ed.reveal; x: 30+ed.slide; y: ed.bh+104; width: ed.marginRight-30; height: 76
                    Btn { objectName: "editorUndo"; x: 1; cy: 41; variant: 3; icon: "undo"; available: ed.cut.undo; tip: ink.tip(qsTr("Annuler", "undo"),"undo","Ctrl + Z"); onClicked: deck.undo() }
                    Btn { objectName: "editorRedo"; x: 48; cy: 41; variant: 3; icon: "redo"; available: ed.cut.redo; tip: ink.tip(qsTr("Rétablir", "redo"),"redo","Ctrl + Y"); onClicked: deck.redo() }
                    Hairline { x: 100; y: 29; height: 24; color: ink.border }
                    Btn { x: 114; cy: 41; width: 176; height: 37; px: 14; variant: 3; text: qsTr("Tout rétablir"); icon: "reset"; tip: qsTr("Revenir au clip d’origine"); onClicked: deck.reset() }
                    Btn { x: 298; cy: 41; width: 182; height: 37; px: 14; text: deck.playing?"Pause":qsTr("Lire le résultat"); icon: deck.playing?"pause":"play"
                        onClicked: ed.playResult(); tip: ink.tip(qsTr("Lire le résultat"),"play",qsTr("Maj + Espace"),qsTr("Écouter le mixage et vérifier les coupes, sans générer de fichier.")) }
                    Row {
                        id: trimTools
                        x: Math.max(498,Math.min((parent.width-width)/2,parent.width-656))
                        y: 22; spacing: 8
                        Btn { objectName: "markIn"; height: 38; width: 44; glyphSize: 21; icon: "trim-start"; tone: ed.trim
                              tip: ink.tip(qsTr("Définir le début ici"),"trim-start","I"); available: deck.ready; onClicked: ed.locate(false) }
                        Btn { objectName: "markOut"; height: 38; width: 44; glyphSize: 21; icon: "trim-end"; tone: ed.trim
                              tip: ink.tip(qsTr("Définir la fin ici"),"trim-end","O"); available: deck.ready; onClicked: ed.locate(true) }
                    }
                    Badge { id: lengthBadge; x: trimTools.x+trimTools.width+16; cy: 41; text: ed.seconds(deck.length)+qsTr(" à exporter") }
                    Btn {
                        x: lengthBadge.x+lengthBadge.width+8; cy: 41; width: Math.min(196,parent.width-271-x); height: 37; px: 14; variant: 3; icon: "cut"
                        visible: deck.omit || ed.cut.cuts.length>0
                        text: width<143?(deck.omit?qsTr("Valider"):String(ed.cut.cuts.length)):deck.omit?qsTr("Valider la coupe"):ed.cut.cuts.length+qsTr(" coupe")+(ed.cut.cuts.length===1?"":"s")
                        tip: deck.omit?ink.tip(qsTr("Conserver cette coupe"),"cut","X",qsTr("Pour retirer ensuite un autre passage.")):ink.tip(qsTr("Coupes du montage"),"cut","",qsTr("Réintégrer un passage retiré."))
                        onClicked: {
                            if (deck.omit) deck.commitCut()
                            else ui.menu(this,ed.cut.cuts.map(g=>({text:ed.tc(g.begin)+"  →  "+ed.tc(g.end),icon:"undo"})),i=>deck.removeCut(i),285,null,qsTr("Réintégrer un passage"))
                        }
                    }
                    Txt { x: parent.width-271-width; cy: 41; visible: !deck.omit && !ed.cut.cuts.length; text: "Zoom"; tone: ink.muted; px: 14 }
                    Btn { x: parent.width-252; cy: 41; icon: "minus"; variant: 3; available: timeline.zoom>1; tip: ink.tip(qsTr("Dézoomer"),"minus","−"); onClicked: timeline.change(.5) }
                    Txt { x: parent.width-201; cy: 41; width: 64; horizontalAlignment: Text.AlignHCenter; text: timeline.zoom+"×"; mono: true; px: 16; weight: 600 }
                    Btn { x: parent.width-130; cy: 41; icon: "plus"; variant: 3; available: timeline.zoom<timeline.maximum; tip: ink.tip(qsTr("Zoomer sur le curseur"),"plus","+"); onClicked: timeline.change(2) }
                    Btn { x: parent.width-41; cy: 41; icon: "maximize"; tip: ink.tip(qsTr("Afficher tout le clip"),"expand","0"); onClicked: timeline.reset() }
                }
                EditorTimeline { id: timeline; opacity: ed.reveal; x: 30+ed.slide; y: ed.bh+180; width: ed.marginRight-30; height: Math.max(188,ed.height-y-32) }
            }
        }
    }
    Loader { anchors.fill: parent; active: ed.notebook; source: "Bookmarks.qml" }
    Loader { anchors.fill: parent; active: ed.largeCrop; source: "VideoCrop.qml" }
    Shortcut { sequence: "Space"; enabled: ed.reading; autoRepeat: false; onActivated: deck.toggle(false) }
    Shortcut { sequence: "Shift+Space"; enabled: ed.keys; autoRepeat: false; onActivated: ed.playResult() }
    Shortcut { sequence: "I"; enabled: ed.keys; onActivated: ed.locate(false) }
    Shortcut { sequence: "O"; enabled: ed.keys; onActivated: ed.locate(true) }
    Shortcut { sequence: "X"; enabled: ed.keys; onActivated: ed.setOmit() }
    Shortcut { sequence: "Del"; enabled: ed.reading && ui.selectedMark>=0; autoRepeat: false; onActivated: ui.removeSelectedMark() }
    Shortcut { sequence: "B"; enabled: ed.reading; onActivated: ed.pin() }
    Shortcut { sequence: "M"; enabled: ed.keys; onActivated: deck.mark(deck.position) }
    Shortcut { sequence: "Home"; enabled: ed.reading; onActivated: ed.jump(0) }
    Shortcut { sequence: "End"; enabled: ed.reading; onActivated: ed.jump(deck.duration-1) }
    Shortcut { sequence: "Left"; enabled: ed.reading; onActivated: deck.step(-1) }
    Shortcut { sequence: "Right"; enabled: ed.reading; onActivated: deck.step(1) }
    Shortcut { sequence: "A"; enabled: ed.keys; onActivated: deck.step(-1) }
    Shortcut { sequence: "Q"; enabled: ed.keys; onActivated: deck.step(-1) }
    Shortcut { sequence: "E"; enabled: ed.keys; onActivated: deck.step(1) }
    Shortcut { sequence: "+"; enabled: ed.keys; onActivated: ed.zoom(2) }
    Shortcut { sequence: "-"; enabled: ed.keys; onActivated: ed.zoom(.5) }
    Connections { target: ui; function onNumberKey(digit) { if (ed.keys && digit===0) ed.zoom(0) } }
    Shortcut { sequence: "0"; enabled: ed.keys; onActivated: ed.zoom(0) }
    Shortcut { sequence: "F"; enabled: ed.reading; onActivated: ui.viewMedia(false) }
    Shortcut { sequence: "Ctrl+Z"; enabled: ed.reading && !studio.pendingTrash; onActivated: deck.undo() }
    Shortcut { sequence: "Ctrl+Shift+Z"; enabled: ed.reading; onActivated: deck.redo() }
    Shortcut { sequence: "Ctrl+Y"; enabled: ed.reading; onActivated: deck.redo() }
    Shortcut { sequence: "Ctrl+T"; enabled: ed.keys && ed.available; onActivated: { deck.pause(); ui.openSheet("CutPanel") } }
    Shortcut { sequence: "Ctrl+E"; enabled: ed.reading; onActivated: ed.send(false) }
    Shortcut { sequence: "F2"; enabled: ed.keys && !!clips.single; onActivated: ui.files("rename") }
}
