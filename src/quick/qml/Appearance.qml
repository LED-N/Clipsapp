import QtQuick

Item {
    id: design
    readonly property var options: studio.options
    readonly property bool alerts: options.clipSavedNotification
    readonly property var slots: prefs.favorites
    readonly property var cues: [
        [options.clipSavedSoundId,options.clipSavedSoundVolume,options.clipSavedSound,"clipSavedSound"],
        [options.screenshots.soundId,options.screenshots.soundVolume,options.screenshots.sound,"screenshotSound"],
        [options.recording.soundId,options.recording.soundVolume,options.recording.sound,"recordSound"],
        [options.stopSoundId,options.stopSoundVolume,options.stopSound,"stopSound"]]
    function save() {
        for (let i=0;i<4;i++) if (!slots[i]?.background) { saved.itemAt(i).store(); return }
        ui.menu(store,slots.map((s,i)=>({text:s.name||(qsTr("Thème ")+(i+1)),dot:s.accent})),i=>saved.itemAt(i).store(),248,null,qsTr("Remplacer"))
    }
    Group {
        id: themes
        title: qsTr("Thème"); icon: "palette"; height: parent.height; width: 604+(parent.width-1147)*.53
        readonly property real tile: (width-70)/3
        Btn { x: parent.width-144; cy: 39; width: 125; height: 33; px: 14; icon: "undo"; variant: 3; text: qsTr("Rétablir"); tip: qsTr("Rétablir le thème Clipsapp"); onClicked: ui.changeTheme(this,0) }
        Repeater {
            model: 3
            delegate: ThemeTile { x: 23+index*(themes.tile+12); y: 100; width: themes.tile; objectName: "theme"+index }
        }
        Txt { x: 24; cy: 258; px: 16; weight: 600; text: qsTr("Mes thèmes") }
        Txt { x: parent.width-width-25; cy: 258; px: 14; mono: true; tone: ink.muted; text: design.slots.filter(t=>!!t.background).length+" / 4" }
        Repeater {
            id: saved
            model: 4
            delegate: ThemeSlot { localScale: design.parent?.scale || 1; width: (themes.width-76)/4; x: 23+index*(width+10); y: 283 }
        }
        Repeater {
            model: [qsTr("Fond"),"Accent",qsTr("Texte")]
            delegate: Item {
                id: code
                required property int index
                required property string modelData
                x: 23+index*(themes.tile+12); y: 350; width: themes.tile; height: 88
                Txt { x: 2; cy: 18; px: 14; weight: 600; tone: ink.sub; text: code.modelData }
                ColorWell { width: parent.width; cy: 57; label: code.modelData; channel: ["background","accent","text"][code.index] }
            }
        }
        SetRow { cy: 465; inset: 25; label: qsTr("Dégradé des boutons"); check: ink.buttons; onFlipped: v=>prefs.custom("buttons",v) }
        ColorWell { x: parent.width-248; cy: 465; width: 157; height: 35; label: qsTr("Fin du dégradé des boutons"); channel: "duo"; visible: ink.buttons }
        SetRow { cy: 511; inset: 25; label: qsTr("Dégradé du fond"); check: ink.landscape; onFlipped: v=>prefs.custom("landscape",v) }
        Choice { x: parent.width-359; cy: 511; height: 35; width: 101; visible: ink.landscape; menuWidth: 178
            options: ["→   0°","↘   45°","↓   90°","↙   135°","←   180°","↖   225°","↑   270°","↗   315°"]
            current: ink.angle%45===0?ink.angle/45:-1; empty: ink.angle+"°"; tip: qsTr("Direction du dégradé")
            onPicked: i=>prefs.custom("angle",i*45) }
        ColorWell { x: parent.width-248; cy: 511; width: 157; height: 35; label: qsTr("Fin du dégradé du fond"); channel: "end"; visible: ink.landscape }
        SetRow { cy: 569; inset: 24; label: "Animations" }
        Segment { x: 158; cy: 569; width: parent.width-185; labels: ["Windows",qsTr("Fluide"),qsTr("Discret"),qsTr("Aucune")]; current: design.options.motion
            tips: [ink.tip(qsTr("Suivre Windows"),"","",qsTr("Le mouvement s’adapte à la préférence du système.")),
                   ink.tip(qsTr("Fluide"),"","",qsTr("Glissements courts et ouvertures en douceur.")),
                   ink.tip(qsTr("Fondu discret"),"","",qsTr("Les écrans se fondent sans se déplacer.")),
                   ink.tip(qsTr("Sans animation"),"","",qsTr("Les changements sont immédiats."))]
            onPicked: i=>prefs.set("motion",i) }
        Hairline { localScale: design.parent?.scale || 1; x: 23; y: parent.height-95; width: parent.width-46 }
        Btn { x: 23; cy: parent.height-47; width: 143; text: qsTr("Copier"); icon: "copy"; tip: ink.tip(qsTr("Copier le thème"),"copy","",qsTr("Partager les couleurs et les dégradés avec un ami.")); onClicked: prefs.copyTheme() }
        Btn { x: 177; cy: parent.height-47; width: 143; text: qsTr("Importer"); icon: "pick"; onClicked: ui.openSheet("NamePanel",{title:qsTr("Importer un thème"),label:qsTr("Code du thème"),limit:320,acceptText:qsTr("Importer"),
            value:"",callback:code=>prefs.importTheme(code)}) }
        Btn { id: store; x: 331; cy: parent.height-47; width: parent.width-354; icon: "plus"; text: qsTr("Enregistrer le thème"); variant: 1
            tip: ink.tip(qsTr("Enregistrer dans Mes thèmes"),"plus","",qsTr("Quatre emplacements sont disponibles.")); onClicked: design.save() }
    }
    Group {
        id: audio
        x: themes.width+23; width: parent.width-x; height: parent.height
        title: qsTr("Notifications et sons"); icon: "sound"
        Item {
            id: notifications
            width: parent.width; height: 347
            readonly property int choice: !design.alerts?0:design.options.studioNotification?1:2
            property bool ready: false
            Component.onCompleted: ready=true
            onChoiceChanged: if (ready && ink.animate) changed.restart()
            ParallelAnimation {
                id: changed
                NumberAnimation { target: notifications; property: "opacity"; from: ink.reduced?.6:.24; to: 1; duration: ink.ms(170); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
                NumberAnimation { target: notifications; property: "y"; from: ink.travel(5); to: 0; duration: ink.ms(170); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            }
            SetRow { cy: 122; label: qsTr("Afficher une notification"); tip: ink.tip(qsTr("Notifications visuelles"),"","",qsTr("Les sons se règlent séparément.")); check: design.alerts; onFlipped: v=>prefs.set("clipSavedNotification",v) }
            Segment { x: 23; cy: 186; width: parent.width-47; labels: ["Clipsapp · 3 s","Windows"]
                tips: [ink.tip(qsTr("Notification Clipsapp"),"","",qsTr("Elle disparaît après trois secondes.")),qsTr("Notification Windows")]
                current: design.options.studioNotification?0:1; enabled: design.alerts
                onPicked: i=>prefs.set("studioNotification",!i) }
            Panel {
                x: 23; y: 231; width: parent.width-46; height: 108; radius: ink.radius; fill: ink.mix(ink.bg,ink.accent,.085)
                Rectangle { x: 0; y: 12; width: 4; height: 83; radius: 2; color: ink.accent }
                Glyph { cx: 48; cy: 54; name: "logo"; d: 45; tone: ink.accent }
                Txt { x: 87; cy: 38; px: 18; weight: 700; text: design.alerts?qsTr("Clip sauvegardé"):qsTr("Notifications désactivées") }
                Txt { x: 87; cy: 73; tone: ink.sub; text: !design.alerts?qsTr("Les sons restent configurables."):design.options.studioNotification?qsTr("Nova Strike   ·   30 s   ·   90 Mo"):qsTr("Exemple de notification Windows") }
                Hit { tip: qsTr("Aperçu de notification"); onClicked: studio.previewNotification() }
            }
        }
        Txt { x: 25; cy: 388; small: true; text: qsTr("Sons de confirmation") }
        Btn { x: parent.width-160; cy: 388; height: 33; width: 137; px: 14; variant: 3; icon: "speaker"; text: "Volumes"; onClicked: ui.openSheet("VolumesPanel",{cues:design.cues}) }
        Repeater {
            model: [qsTr("Clip sauvegardé"),qsTr("Capture d’écran"),qsTr("Début d’enregistrement"),qsTr("Fin d’enregistrement")]
            delegate: Item {
                id: row
                required property string modelData
                required property int index
                readonly property var cue: design.cues[index]
                width: parent.width; height: 60; y: 412+index*69
                Txt { x: 25; cy: 30; text: row.modelData; weight: 600; width: parent.width-311 }
                Btn {
                    objectName: "sound-"+row.index
                    x: parent.width-278; cy: 30; width: 151; caret: true; alignLeft: true
                    text: prefs.sounds.find(item=>item.id===row.cue[0])?.text||qsTr("Choisir…")
                    tip: ink.tip(text,"sound","",qsTr("Choisir un son   ·   Volume ")+row.cue[1]+qsTr(" %"))
                    onClicked: ui.openSheet("SoundPanel",{eventName:row.modelData,selected:row.cue[0],gain:row.cue[1],setting:row.cue[3]+"Id"})
                }
                Btn { x: parent.width-112; cy: 30; height: 36; variant: 2; icon: "play"; glyphSize: 16; tip: qsTr("Écouter à ")+row.cue[1]+qsTr(" %"); onClicked: prefs.listen(row.cue[0],row.cue[1]) }
                Toggle { cx: parent.width-44; cy: 30; checked: !!row.cue[2]; tip: checked?qsTr("Désactiver ce son"):qsTr("Activer ce son"); onFlipped: v=>prefs.set(row.cue[3],v) }
            }
        }
    }
}
