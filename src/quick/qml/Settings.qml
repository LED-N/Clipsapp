import QtQuick

Item {
    id: settings
    readonly property var labels: [qsTr("Capture et replay"),qsTr("Pistes audio"),qsTr("Raccourcis"),qsTr("Apparence"),qsTr("Système")]
    readonly property var glyphs: ["video","wave","keyboard","palette","storage"]
    readonly property int section: Math.max(0, Math.min(4, ui.detail))
    readonly property var active: studio.profile
    readonly property bool locked: section<2 && !!studio.capture.busy
    readonly property var profiles: studio.options.profiles
    readonly property real railWidth: Math.max(240,Math.min(281,width-1229))
    property bool built: false
    property int lastSection: 0
    property int direction: 1
    Component.onCompleted: { lastSection=section; built=true; prefs.observe(section) }
    Component.onDestruction: prefs.observe(-1)
    onSectionChanged: if (built) {
        direction=lastSection<section?1:-1; lastSection=section
        outgoing.fade(section)
        prefs.observe(section); content.contentY=0; change.restart()
    }
    function stepBack() {
        return !!body.item && !!body.item.stepBack && body.item.stepBack()
    }
    function requestLeave(dest,sub) {
        if (!studio.dirty) return true
        ui.openSheet("PendingPanel",{destination:dest,detail:sub})
        return false
    }
    function profileDialog(op) {
        const name=active.name
        if (op==="remove") {
            ui.confirm(qsTr("Supprimer ce profil ?"),qsTr("Le profil « %1 » sera retiré une fois les réglages enregistrés. Les fichiers restent dans la bibliothèque.").arg(name),qsTr("Supprimer"),()=>prefs.manageProfile(op,""),true)
            return
        }
        const title=op==="rename"?qsTr("Renommer le profil"):op==="new"?qsTr("Nouveau profil"):qsTr("Dupliquer le profil")
        ui.openSheet("NamePanel",{title:title,label:qsTr("Nom du profil"),value:op==="rename"?name:op==="new"?"":name+qsTr(" (copie)"),
            callback:value=>{ prefs.manageProfile(op,value); return true }})
    }
    function profilesMenu(owner) {
        const choices=profiles.map(p=>({text:p.name,checked:p.id===active.id}))
        const actions=["new","rename","copy","remove"]
        choices.push({icon:"plus",text:qsTr("Nouveau profil")},{icon:"edit",text:qsTr("Renommer")},{icon:"copy",text:qsTr("Dupliquer")},{icon:"trash",text:qsTr("Supprimer"),danger:true,disabled:profiles.length===1})
        ui.menu(owner,choices,i=>{
            if (i<profiles.length) prefs.manageProfile("switch",profiles[i].id)
            else profileDialog(actions[i-profiles.length])
        },261)
    }
    Rectangle {
        id: sidebar
        width: settings.railWidth; height: parent.height
        color: ink.soft
        Hairline { x: parent.width-width; height: parent.height }
        Txt { x: 28; cy: 77; text: qsTr("Réglages"); px: 30; weight: 700 }
        Txt { x: 29; cy: 145; text: qsTr("Profil de capture"); small: true }
        Btn {
            id: profilesBox
            x: 28; cy: 191; width: parent.width-99
            alignLeft: true; caret: true; text: settings.active.name
            available: !studio.capture.busy; tip: ink.tip(qsTr("Profils de capture"),"settings","",qsTr("Changer de profil, en créer un ou renommer celui-ci."))
            onClicked: settings.profilesMenu(this)
        }
        Btn { x: parent.width-63; cy: 191; height: 36; icon: "copy"; tone: ink.sub; tip: qsTr("Dupliquer le profil"); available: !studio.capture.busy; onClicked: settings.profileDialog("copy") }
        SlidingFill { x: 15; width: parent.width-28; height: 49; radius: 12; target: 266+60*settings.section }
        Repeater {
            model: settings.labels
            delegate: Btn {
                required property string modelData
                required property int index
                x: 15; width: sidebar.width-28; height: 49; cy: 290+60*index
                alignLeft: true; inset: 18; px: 16; radius: 12
                icon: settings.glyphs[index]; text: modelData; glyphSize: 19
                tone: settings.section===index?ink.accent:hovered?ink.text:ink.sub
                variant: 3
                objectName: "settings-"+index
                onDownChanged: {
                    if (down && settings.section!==index && !change.running) outgoing.prepare(index)
                    else if (!down) Qt.callLater(outgoing.cancel)
                }
                onClicked: ui.go(6,index)
            }
        }
        readonly property real footer: Math.max(0,Math.min(54,917-height))
        Hairline { x: 28; y: 589-Math.min(13,sidebar.footer); width: parent.width-54 }
        Btn { x: 15; inset: 18; cy: 631-Math.min(23,sidebar.footer); width: parent.width-28; alignLeft: true; variant: 3; text: qsTr("Diagnostic"); icon: "diagnostic"; onClicked: ui.go(20,settings.section) }
        Btn { x: 15; inset: 18; cy: 687-Math.min(27,sidebar.footer); width: parent.width-28; alignLeft: true; variant: 3; text: qsTr("Bienvenue"); icon: "welcome"; onClicked: ui.go(13) }
        Btn { x: 29; cy: parent.height-149+sidebar.footer*.64; width: parent.width-59; variant: 3; text: qsTr("Annuler"); icon: "undo"; tip: qsTr("Rétablir les réglages enregistrés"); onClicked: { ui.settleTheme(); studio.revertConfig() } }
        Btn { x: 29; cy: parent.height-92+sidebar.footer*.64; width: parent.width-59; variant: 1; text: qsTr("Enregistrer"); icon: "check"; tip: ink.tip(qsTr("Enregistrer les réglages"),"save","Ctrl S"); onClicked: { ui.settleTheme(); studio.saveConfig() } }
    }
    Shortcut { sequence: "Ctrl+S"; enabled: !ui.modal; onActivated: { ui.settleTheme(); studio.saveConfig() } }
    PageFade {
        id: outgoing; objectName: "sectionFreeze"
        x: details.x; width: details.width; height: details.height
        pageItem: details
    }
    Item {
        id: details
        x: sidebar.width+40; height: parent.height; width: parent.width-x-41
        Txt { cy: 75; text: settings.labels[settings.section]; px: 34; weight: 700 }
        Txt { visible: !settings.locked; x: parent.width-width; width: Math.min(implicitWidth,parent.width-430); cy: 77; small: true; tone: ink.accent
            text: (studio.capture.busy?qsTr("Capture en cours   /   "):qsTr("Profil   /   "))+settings.active.name+(studio.dirty?"   •":"") }
        Item {
            id: lockNote
            objectName: "settings-lock"
            readonly property var stateData: studio.capture
            readonly property bool replay: !!stateData.active
            readonly property bool recording: !!stateData.recording
            readonly property real anchorX: (replay?ui.replayAnchor:ui.recordAnchor)-details.x
            readonly property real pointerX: Math.max(26,Math.min(width-40,anchorX-x-7.5))
            readonly property color surface: ink.mix(ink.bg,ink.accent,.105)
            readonly property color edge: ink.mix(ink.bg,ink.accent,.28)
            width: Math.min(548,parent.width-345); height: 68
            x: Math.max(344,Math.min(parent.width-width,anchorX-width*.42)); y: 27
            opacity: settings.locked?1:0; visible: opacity>0
            Behavior on opacity { NumberAnimation { duration: ink.ms(180) } }
            Rectangle {
                objectName: "lock-arrow"
                x: lockNote.pointerX; y: -7
                width: 15; height: 15; rotation: 45; radius: 2
                color: lockNote.surface; border.color: lockNote.edge
            }
            Rectangle { anchors.fill: parent; radius: ink.radius; color: lockNote.surface; border.color: lockNote.edge }
            Rectangle {
                x: lockNote.pointerX; y: -1
                width: 15; height: 3; color: lockNote.surface
            }
            Glyph { cx: 28; cy: 34; d: 19; name: "lock"; tone: ink.accent }
            Txt { x: 54; cy: 22; text: qsTr("Réglages verrouillés"); weight: 650; tone: ink.accent }
            Txt {
                objectName: "lock-reason"; x: 54; cy: 46; width: parent.width-66; px: 14; tone: ink.text
                text: lockNote.stateData.stopping?qsTr("Fin de la capture en cours…"):
                      lockNote.replay && lockNote.recording?qsTr("Arrêtez le replay et l’enregistrement dans la barre du haut."):
                      lockNote.replay?qsTr("Désactivez « Replay actif » en haut pour les modifier."):
                      lockNote.recording?qsTr("Arrêtez l’enregistrement depuis la barre du haut."):
                      qsTr("Attendez la fin du démarrage de la capture.")
            }
        }
        Hairline { x: 1; y: 119; width: parent.width-2 }
        Flickable {
            id: content
            x: -9; y: 126; width: parent.width+22; height: parent.height-y-10
            contentHeight: body.height*body.scale+48
            clip: true; boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            Loader {
                id: body
                objectName: "settingsContent"
                x: 10; y: 21
                width: Math.max(1147,content.width-23)
                height: Math.max(711,Math.min(860,settings.height-217))
                transformOrigin: Item.TopLeft
                scale: Math.min(1,(content.width-23)/width)
                source: ["CaptureSettings","AudioSettings","Hotkeys","Appearance","SystemSettings"][settings.section]+".qml"
            }
        }
        ScrollThumb { view: content }
        ParallelAnimation {
            id: change
            onFinished: outgoing.release()
            NumberAnimation { target: details; property: "opacity"; from: ink.animate?outgoing.startOpacity:1; to: 1; duration: ink.ms(345); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: details; property: "scale"; from: 1-ink.travel(.004); to: 1; duration: ink.ms(345); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: details; property: "y"; from: ink.travel(25*settings.direction); to: 0; duration: ink.ms(345); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        }
    }
}
