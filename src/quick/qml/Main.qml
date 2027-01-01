import QtQuick
import Clipsapp 1.0

Item {
    id: view
    width: 1600
    height: 1000
    // The reference canvas is 1600 × 1000. Keep enough logical room for the
    // inspector and timeline, then grow the grid on wide displays.
    readonly property real ratio: Math.max(.45, Math.min(1.27, width/1450, height/927,
                                                         Math.pow(width/1600,.8), Math.pow(height/1000,.83)))
    StudioPalette { id: ink }
    // Use the animation clock instead of forcing an extra redraw after each
    // rendered frame. There is no continuous timer on an idle library.
    FrameAnimation {
        running: deck.playing && studio.visible && studio.visibility!==Window.Minimized
        onTriggered: deck.present()
    }
    Item {
        id: ui
        objectName: "scene"
        scale: view.ratio
        transformOrigin: Item.TopLeft
        width: Math.ceil(view.width/scale); height: Math.ceil(view.height/scale)
        focus: true
        property int page: 0
        Component.onCompleted: if (studio.firstLaunch) page=13
        property rect movieOrigin: Qt.rect(0,0,0,0)
        property int previous: 0
        property int previousDetail: 0
        property int detail: 0
        readonly property real replayAnchor: top.replayAnchor
        readonly property real recordAnchor: top.recordAnchor
        property bool tabFocus: false
        property var shelf: page===2||page===4?shots:clips
        property bool typing: studio.activeFocusItem instanceof TextInput || studio.activeFocusItem instanceof TextEdit
        readonly property bool inLibrary: !fullscreen && (page===0 || page===2)
        readonly property bool libraryKeys: inLibrary && !typing && !modal && !menuOpen
        readonly property bool permanentDelete: !!studio.options.permanentDelete
        readonly property string deleteLabel: permanentDelete?qsTr("Supprimer"):qsTr("Corbeille")
        readonly property var deleteTip: permanentDelete?
            ink.tip(qsTr("Supprimer définitivement"),"trash",qsTr("Suppr"),qsTr("Vous avez cinq secondes pour annuler avec Ctrl + Z.")):
            ink.tip(qsTr("Mettre à la corbeille"),"trash",qsTr("Suppr"),qsTr("Récupération possible dans la Corbeille Windows."))
        property real reviewHeight: 273
        property bool collapsed: false
        onCollapsedChanged: {
            deck.collapse(collapsed)
            if (!collapsed && page===0 && clips.single) deck.select(clips.single)
        }
        property bool fullscreen: false
        property bool viewingPhotos: false
        property bool maximized: false
        property var sharePaths: []
        property real selectedMark: -1
        function selectMark(at) {
            deck.pause()
            deck.seek(at)
            selectedMark=at
        }
        function removeSelectedMark() {
            if (selectedMark<0 || !clips.single || clips.single.path!==deck.path) return false
            const at=selectedMark
            selectedMark=-1
            deck.removeMark(at)
            return true
        }
        Connections {
            target: deck
            function onSourceChanged() { ui.selectedMark=-1 }
            function onMarksChanged() { if (!deck.marks.some(m=>m.time===ui.selectedMark)) ui.selectedMark=-1 }
            function onPositionChanged() { if (ui.selectedMark>=0 && Math.abs(deck.position-ui.selectedMark)>48) ui.selectedMark=-1 }
            function onStatusChanged() { if (deck.playing) ui.selectedMark=-1 }
        }
        Connections { target: clips; function onSelectionChanged() { ui.selectedMark=-1 } }
        // Keep the last audio format for this session.
        property int audioExportFormat: 0
        property int shareFrom: 0
        property int shareDetail: 0
        // Every shortcut uses the same confirmation, including the editor and compressor.
        function openShare(paths) {
            if (work.mode==="share" || work.mode==="local") { openSheet("JobPanel"); return }
            if (work.running) { studio.notice(qsTr("Traitement en cours"),qsTr("Attendez sa fin avant de partager."),"clock"); return }
            if (!paths.length) { studio.notice(qsTr("Sélectionnez un ou plusieurs clips"),qsTr("Choisissez les fichiers à partager."),"share"); return }
            const media=paths.length===1 ? clips.item(paths[0]) : null
            if (paths.length===1 && !media) { studio.notice(qsTr("Clip indisponible")); return }
            if (work.mode==="storage") work.finish()
            deck.pause()
            webShare.reset()
            if (media) {
                if (page===0) collapsed=false
                if (page===5) deck.page(11)
                deck.select(media)
            }
            openSheet("SharePanel",{paths:paths.slice(),identity:media?.fileKey||""})
        }
        function share(paths) {
            if (work.mode==="share" || work.mode==="local") { openSheet("JobPanel"); return }
            if (work.running) { studio.notice(qsTr("Une compression est en cours"),qsTr("Attendez sa fin ou annulez-la."),"clock"); return }
            if (work.mode==="storage") work.finish()
            if (!paths.length) { studio.notice(qsTr("Sélectionnez un ou plusieurs clips"),qsTr("Choisissez les fichiers à préparer pour Discord."),"share"); return }
            sharePaths=paths.slice()
            shareFrom=page; shareDetail=detail
            go(11)
        }
        // A hover may prime the play control, never a library tile or a
        // background capture. No playback is started until the actual click.
        function nearPlay() {
            if (!deck.playing && !studio.filesBusy && !studio.capture.recording && !studio.capture.active
                    && !ui.modal && !ui.menuOpen) deck.prepareResume()
        }
        function viewMedia(photos) {
            if (fullscreen || !(photos?shots:clips).single) return
            if (page===0 && !photos) collapsed=false
            viewingPhotos=photos
            popup.dismiss(); bubble.dismiss()
            maximized=studio.visibility===Window.Maximized
            fullscreen=true
            studio.windowAction("full")
        }
        function exitMedia() {
            if (!fullscreen) return
            if (!viewingPhotos) {
                deck.pause()
                deck.fit(page===3?1280:640,page===3?720:360)
            }
            fullscreen=false
            studio.windowAction(maximized?"max":"normal")
            forceActiveFocus()
        }
        readonly property var pages: ({0:"Library",2:"Gallery",3:"Editor",4:"Annotation",5:"Compressor",6:"Settings",11:"Discord",13:"Welcome",20:"Diagnostics",26:"Journal"})
        onPageChanged: {
            if (page!==3) selectedMark=-1
            deck.page(page)
            if ((page===0 || page===3) && clips.single) deck.select(clips.single)
            if (page===11 && sharePaths.length===1) deck.select(clips.item(sharePaths[0]))
            if (page===5) packing.open()
            else if (page!==11) packing.close()
        }
        function hint(item,spec) { bubble.queue(item,spec) }
        function unhint(item) { bubble.dismiss(item) }
        function refreshHint(item,spec) { if (bubble) bubble.updateText(item,spec) }
        function settleTheme() { if (fallback.running || spread.active) spread.stop() }
        function changeTheme(owner,index,point=null) {
            bubble.dismiss()
            popup.dismiss()
            fallback.stop()
            spread.stop()
            if (!ink.animate || !studio.visible) { prefs.preset(index); return }
            const origin=owner.mapToItem(ui,point?point.x:owner.width/2,point?point.y:owner.height/2)
            const ticket=++spread.ticket
            spread.origin=origin
            spread.choice=index
            const size=Qt.size(Math.min(2560,Math.ceil(view.width*Screen.devicePixelRatio)),Math.min(1600,Math.ceil(view.height*Screen.devicePixelRatio)))
            if (!scene.grabToImage(result=>{
                if (ticket!==spread.ticket) return
                spread.picture=result
                spread.active=true
            },size)) prefs.preset(index)
            else fallback.restart()
        }
        function preparePage(dest) {
            if (dest!==page && page!==13 && !entrance.running && !spread.active && !fallback.running) outgoing.prepare(dest)
        }
        function endPress() { Qt.callLater(outgoing.cancel) }
        function go(dest, sub=0, force=false) {
            if (fullscreen) exitMedia()
            if (modal) return
            if (dest!==page || sub!==detail) settleTheme()
            if (!force && dest!==page && stage.item && stage.item.requestLeave && !stage.item.requestLeave(dest,sub)) return
            if (dest!==page && stage.item && stage.item.remember) stage.item.remember()
            if (dest!==page && studio.pendingTrash) studio.cancelSelectionTrash()
            if (dest<0) { dest=previous; sub=previousDetail }
            bubble.dismiss()
            popup.dismiss()
            if (dest===26 && page!==26) { previous=page; previousDetail=detail }
            if (dest===6 || dest===3) detail=sub
            if (dest!==page) {
                if (typing) forceActiveFocus()
                const railFor=p=>p===26?4:(p===2||p===4)?1:(p===5||p===11)?2:(p===6||p===20||p===13)?3:0
                const full=page===13 || dest===13
                const across=railFor(page)===railFor(dest)
                const step=page<dest?1:-1
                const lift=dest===3 && page===0 && movieOrigin.width>0
                if (!lift) movieOrigin=Qt.rect(0,0,0,0)
                entrance.stop()
                stage.x=0; stage.y=0; stage.scale=1; stage.opacity=1
                stage.dx=ink.travel(across && !full?27*step:0)
                stage.dy=ink.travel(across || full?0:32*step)
                stage.shrink=ink.travel(full?.038:across?0:.009)
                stage.span=ink.reduced?105:full?360:across?320:385
                outgoing.fade(dest)
                page=dest
                if (ink.animate && !lift) entrance.start()
            }
            if (dest!==6 && dest!==3) detail=sub
        }
        readonly property bool menuOpen: popup.visible
        readonly property bool modal: !!sheet.item || !!completion.item
        function confirm(title,description,label,callback,destructive=false,cancel=null) {
            openSheet("ConfirmPanel",{title:title,description:description,label:label,callback:callback,destructive:destructive,cancel:cancel})
        }
        function openSheet(name,properties={}) {
            if (studio.pendingTrash) studio.cancelSelectionTrash()
            popup.dismiss()
            bubble.dismiss()
            sheet.setSource(name+".qml",properties)
            sheet.forceActiveFocus()
        }
        function closeSheet() {
            bubble.dismiss()
            popup.dismiss()
            if (completion.item) {
                completion.source=""
                const previous=completion.previousFocus
                completion.previousFocus=null
                if (previous && previous.visible && previous.enabled) previous.forceActiveFocus()
                else if (sheet.item) sheet.forceActiveFocus()
                else forceActiveFocus()
                return
            }
            if (sheet.item?.objectName==="share-panel") {
                if (page===5) deck.page(5)
                webShare.reset()
            }
            sheet.source=""
            forceActiveFocus()
        }
        // A drawer can finish sliding out underneath a newly arrived job result.
        // Never dismiss that result or a panel that replaced the drawer.
        function drawerClosed(owner) {
            if (sheet.item!==owner) return
            if (!completion.item) { bubble.dismiss(); popup.dismiss() }
            sheet.source=""
            if (!completion.item) forceActiveFocus()
        }
        function files(action) {
            if (!shelf.selection.length) return
            openSheet("FilePanel",{action:action,paths:shelf.selection.slice(),original:shelf.single?shelf.single.details.name:""})
        }
        function menu(owner,items,choose,width=248,point=null,title="") { popup.open(owner,items,choose,width,point,title) }
        function clear() {
            if (popup.visible) popup.dismiss()
            else if (completion.item) completion.item.dismiss()
            else if (modal) sheet.item.dismiss()
            else if (fullscreen) exitMedia()
            else if (stage.item && stage.item.stepBack && stage.item.stepBack()) return
            else if (inLibrary) {
                if (stage.item && stage.item.dismissSelection) stage.item.dismissSelection()
                else shelf.clear()
            } else if (page===26) go(-1)
            else if (page===20) go(6,detail)
            else if (page===11) go(shareFrom,shareDetail)
            else go(page===4?2:0)
        }
        function libraryAction(action) {
            if (stage.item && stage.item.command) stage.item.command(action)
        }
        // QML Shortcuts handle regular digits. Only unmatched key events reach
        // this fallback, e.g. an unshifted number-row key on French Windows.
        signal numberKey(int digit)
        function dispatchNumber(event) {
            if (modal || typing || menuOpen || fullscreen || (event.modifiers & (Qt.MetaModifier|Qt.AltModifier))) return false
            const digit=prefs.shortcutKey(event.key,event.nativeScanCode)-Qt.Key_0
            if (digit<0 || digit>9) return false
            if (event.modifiers & Qt.ControlModifier) {
                if (digit<1 || digit>5) return false
                if (!event.isAutoRepeat) go([0,2,5,6,26][digit-1])
            } else if ((page===6 && detail===3 && digit>=1 && digit<=3) || (page===3 && digit===0)) {
                if (!event.isAutoRepeat) numberKey(digit)
            } else return false
            return true
        }
        Keys.onPressed: event=>{
            if (event.key===Qt.Key_Tab || event.key===Qt.Key_Backtab) tabFocus=true
            if (event.key===Qt.Key_Escape) { clear(); event.accepted=true }
            else if (libraryKeys && !(event.modifiers & (Qt.ControlModifier|Qt.AltModifier|Qt.MetaModifier)) &&
                     [Qt.Key_Left,Qt.Key_Right,Qt.Key_Up,Qt.Key_Down,Qt.Key_Home,Qt.Key_End].includes(event.key)) {
                shelf.step(event.key,!!(event.modifiers & Qt.ShiftModifier))
                event.accepted=true
            } else if (dispatchNumber(event)) event.accepted=true
        }
        TapHandler { acceptedButtons: Qt.LeftButton | Qt.RightButton; onPressedChanged: if (pressed) ui.tabFocus=false }
        // Results are independent of navigation. Keep an existing dialog (and
        // text input) underneath so a completed job cannot discard edits.
        Connections {
            target: work
            function onReady() {
                Qt.callLater(()=>{
                    if (!work.mode || work.running || completion.item || sheet.item?.objectName==="result-dialog") return
                    popup.dismiss()
                    bubble.dismiss()
                    completion.previousFocus=studio.activeFocusItem
                    completion.setSource(work.mode==="storage"?"StorageDone.qml":"JobPanel.qml")
                    completion.forceActiveFocus()
                })
            }
            function onSuggested() {
                Qt.callLater(()=>{
                    if (!ui.modal && !studio.pendingTrash && work.suggestions.levels)
                        ui.confirm(work.suggestions.game?qsTr("Volumes pour %1 ?").arg(work.suggestions.game):qsTr("Utiliser ces volumes par défaut ?"),
                        qsTr("Ces niveaux reviennent souvent dans vos exports. Les appliquer aux prochains montages ?\n\n")+work.suggestions.levels,
                        qsTr("Appliquer"),()=>work.mix(true),false,()=>work.mix(false))
                })
            }
        }
        Connections {
            target: studio
            function onNavigate(page,sub) { ui.go(page,sub) }
            function onUpdateProgressRequested() {
                if (!ui.modal && !studio.pendingTrash) ui.openSheet("UpdatePanel")
            }
            function onQuitRequested(recording,working) {
                if (ui.modal) { studio.notice(qsTr("Fermez le panneau ouvert avant de quitter.")); return }
                if (ui.fullscreen) ui.exitMedia()
                const stop=()=>{
                    if (studio.dirty) ui.openSheet("PendingPanel",{leave:()=>studio.finishQuit()})
                    else studio.finishQuit()
                }
                const warnings=[]
                if (recording) warnings.push(qsTr("L’enregistrement sera arrêté et sauvegardé."))
                if (working) warnings.push(qsTr("Le traitement en cours sera annulé. Les fichiers déjà terminés seront conservés."))
                if (deck.editing.reducing) warnings.push(qsTr("La réduction de bruit en cours s’arrêtera."))
                if (ui.page===4 && !stage.item.canLeave) warnings.push(qsTr("Les annotations non enregistrées seront perdues."))
                if (warnings.length) ui.confirm(qsTr("Quitter Clipsapp ?"),warnings.join("\n"),qsTr("Quitter"),stop,true)
                else stop()
            }
            function onActiveChanged() { if (!studio.active) { bubble.dismiss(); outgoing.release() } }
        }
        // Keep the page in its original position while panels open and close.
        Item {
            id: scene
            objectName: "workspaceScene"
            anchors.fill: parent
            Image {
                anchors.fill: parent
                objectName: "sceneBackdrop"
                source: ink.land(ink.palette)
                // The default backdrop contains only a smooth gradient and
                // two soft halos. Keep all sharp motifs at full resolution.
                sourceSize: ink.style===0 && !studio.software?Qt.size(640,400):Qt.size(1600,1000)
                smooth: true
                cache: false
            }
            Rail { id: rail; height: parent.height; visible: !ui.fullscreen && ui.page!==13 }
            TitleBar { id: top; x: 90; width: parent.width-90; visible: !ui.fullscreen && ui.page!==13 }
            Item {
                x: ui.page===13?0:90; y: ui.page===13?0:72; visible: !ui.fullscreen
                width: parent.width-x; height: parent.height-y
                clip: true
                PageFade { id: outgoing; objectName: "railFreeze"; anchors.fill: parent; pageItem: stage }
                Loader {
                    id: stage
                    property int dx: 0
                    property int dy: 0
                    property real shrink: 0
                    property int span: 385
                    width: parent.width; height: parent.height
                    source: ui.pages[ui.page]+".qml"
                }
                ParallelAnimation {
                    id: entrance
                    onFinished: outgoing.release()
                    NumberAnimation { target: stage; property: "opacity"; from: outgoing.startOpacity; to: 1; duration: stage.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
                    NumberAnimation { target: stage; property: "y"; from: stage.dy; to: 0; duration: stage.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
                    NumberAnimation { target: stage; property: "x"; from: stage.dx; to: 0; duration: stage.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
                    NumberAnimation { target: stage; property: "scale"; from: 1-stage.shrink; to: 1; duration: stage.span; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
                }
            }
        }
        // The old scene lives for this transition only. Both selections are painted
        // normally in both versions, so they never disappear during the reveal.
        Timer {
            id: fallback
            interval: 345
            onTriggered: spread.stop(true)
        }
        Loader {
            id: spread
            z: 1
            anchors.fill: parent
            active: false
            property point origin
            property int choice
            property int ticket: 0
            property var picture
            function stop(commit=false) {
                ++ticket
                if (commit || fallback.running) {
                    fallback.stop()
                    prefs.preset(choice)
                }
                active=false
                picture=null
            }
            sourceComponent: Item {
                id: transition
                objectName: "themeTransition"
                property real radius: -12
                Loader {
                    anchors.fill: parent
                    active: studio.software
                    sourceComponent: SoftwareReveal {
                        image: spread.picture.image
                        radius: transition.radius
                        centre: spread.origin
                        tint: ink.accent
                    }
                }
                Image {
                    id: previousTheme
                    anchors.fill: parent
                    visible: false; asynchronous: false; cache: false
                    source: studio.software?"":spread.picture?.url||""
                }
                Component.onCompleted: {
                    fallback.stop()
                    prefs.preset(spread.choice)
                    bloom.start()
                }
                ShaderEffect {
                    anchors.fill: parent
                    visible: !studio.software
                    property variant source: previousTheme
                    property real radius: transition.radius
                    property color inkColor: ink.accent
                    property vector2d centre: Qt.vector2d(spread.origin.x,spread.origin.y)
                    property vector2d dimensions: Qt.vector2d(width,height)
                    fragmentShader: "qrc:/Studio/reveal.frag.qsb"
                }
                NumberAnimation {
                    id: bloom
                    target: transition; property: ink.reduced?"opacity":"radius"
                    from: ink.reduced?1:0; to: ink.reduced?0:Math.hypot(Math.max(spread.origin.x,ui.width-spread.origin.x),Math.max(spread.origin.y,ui.height-spread.origin.y))+32
                    duration: ink.reduced?145:790; easing.type: Easing.BezierSpline; easing.bezierCurve: [.32,.08,.19,1,1,1]
                    onFinished: spread.stop()
                }
            }
        }
        Loader { anchors.fill: parent; active: ui.fullscreen; focus: active; source: "Viewer.qml"; z: 1 }
        Loader { id: sheet; anchors.fill: parent; z: 2; enabled: !completion.item }
        Loader { id: completion; property Item previousFocus; anchors.fill: parent; z: 2.5 }
        Notice { id: message; x: Math.max(100,ui.width-680-width); y: studio.pendingTrash?185:10; z: 3 }
        BinNotice { z: 3 }
        QuickMenu { id: popup; z: 4 }
        Hint { id: bubble; z: 5 }
        Shortcut { sequence: "Ctrl+F"; enabled: !ui.modal && !ui.fullscreen; onActivated: top.focusSearch() }
        Shortcut { sequence: "Ctrl+1"; onActivated: ui.go(0) }
        Shortcut { sequence: "Ctrl+2"; onActivated: ui.go(2) }
        Shortcut { sequence: "Ctrl+3"; onActivated: ui.go(5) }
        Shortcut { sequence: "Ctrl+4"; onActivated: ui.go(6) }
        Shortcut { sequence: "Ctrl+5"; onActivated: ui.go(26) }
        Shortcut { sequence: "Alt+T"; onActivated: ui.page===6 && ui.detail===3 ? ui.go(0) : ui.go(6,3) }
        Shortcut { sequence: "Ctrl+A"; enabled: ui.libraryKeys; onActivated: ui.shelf.selectAll() }
        Shortcut { sequence: "Ctrl+C"; enabled: ui.libraryKeys; onActivated: studio.copy(ui.shelf.selection,ui.page===2 && !!ui.shelf.single) }
        Shortcut { sequence: "Del"; autoRepeat: false; enabled: ui.libraryKeys; onActivated: if (ui.page!==0 || !ui.removeSelectedMark()) ui.libraryAction("trash") }
        Shortcut { sequence: "Shift+Del"; enabled: ui.libraryKeys; onActivated: ui.libraryAction("permanent") }
        Shortcut { sequence: "F2"; enabled: ui.libraryKeys; onActivated: ui.libraryAction("rename") }
        Shortcut { sequences: ["Return","Enter"]; enabled: ui.libraryKeys; onActivated: ui.libraryAction("open") }
        Shortcut { sequence: "Space"; enabled: ui.libraryKeys; onActivated: ui.libraryAction("play") }
        Shortcut { sequence: "F"; enabled: ui.libraryKeys; onActivated: ui.libraryAction("favorite") }
        Shortcut { sequence: "B"; enabled: ui.libraryKeys && ui.page===0 && !!clips.single; onActivated: ui.libraryAction("marks") }
        Shortcut { sequence: "Ctrl+P"; enabled: ui.libraryKeys && ui.page===0 && !!clips.single; onActivated: ui.collapsed=!ui.collapsed }
        Shortcut { sequence: "F11"; enabled: ui.libraryKeys; onActivated: ui.viewMedia(ui.page===2) }
        Shortcut { sequence: "F5"; onActivated: studio.refresh() }
    }
    Repeater {
        model: [Qt.LeftEdge,Qt.RightEdge,Qt.TopEdge,Qt.BottomEdge,Qt.LeftEdge|Qt.TopEdge,Qt.LeftEdge|Qt.BottomEdge,Qt.RightEdge|Qt.TopEdge,Qt.RightEdge|Qt.BottomEdge]
        delegate: MouseArea {
            required property int modelData
            required property int index
            enabled: studio.visibility===Window.Windowed
            x: modelData & Qt.RightEdge ? view.width-width : 0
            y: modelData & Qt.BottomEdge ? view.height-height : 0
            width: index>=4?8:index<2?5:view.width
            height: index>=4?8:index<2?view.height:5
            cursorShape: index<2?Qt.SizeHorCursor:index<4?Qt.SizeVerCursor:index===4||index===7?Qt.SizeFDiagCursor:Qt.SizeBDiagCursor
            onPressed: studio.startResize(modelData)
        }
    }
}
