import QtQuick

Item {
    id: keys
    readonly property var options: studio.options
    readonly property var shortcuts: [studio.profile.replay.hotkey,options.recording.hotkey,options.bookmarks.hotkey,options.screenshots.hotkey,options.screenshots.regionHotkey]
    readonly property var blocked: shortcuts.map((name,i)=>!!name && prefs.keyConflicts[i]===name)
    readonly property int conflicts: blocked.filter(b=>b).length
    readonly property bool pending: prefs.keyConflicts.some((key,i)=>!!key && !blocked[i])
    readonly property var actions: [qsTr("Sauvegarder le replay"),qsTr("Lancer ou arrêter l’enregistrement"),qsTr("Poser un signet"),qsTr("Capturer l’écran ou la fenêtre"),qsTr("Capturer une zone")]
    readonly property var device: prefs.pad
    readonly property string selected: device.model
    readonly property real split: 597+(width-1147)*.48
    function keyboard(i) { ui.openSheet("KeyPanel",{action:i,label:actions[i],current:shortcuts[i]}) }
    function assign(shot) { ui.openSheet("PadPanel",{shot:shot,chosen:selected,deviceId:device.id}) }
    function choose(owner) {
        const devices=device.devices
        ui.menu(owner,devices.map(p=>({text:p.name,icon:p.online?"pad":"",checked:p.id===device.id})),
                i=>prefs.selectPad(devices[i].id),268)
    }
    function display(name) {
        return name?ink.shortcut(name):qsTr("Non défini")
    }
    Group {
        title: qsTr("Clavier"); icon: "keyboard"
        width: keys.split; height: parent.height
        Repeater {
            model: keys.actions
            delegate: Item {
                id: row
                required property string modelData
                required property int index
                width: parent.width; height: 91; y: 81+index*91
                readonly property string shortcut: keys.display(keys.shortcuts[index])
                readonly property bool blocked: keys.blocked[index]
                Txt { x: 25; cy: 45; weight: 600; width: key.x-x-12; text: row.modelData }
                Btn { id: key; x: parent.width-width-164; cy: 45; width: Math.min(196,Math.max(132,implicitWidth)); inset: 9
                    objectName: "shortcut-"+row.index
                    text: row.shortcut; variant: 2; icon: row.blocked?"warn":""; glyphSize: 15
                    tone: row.blocked?ink.gold:ink.accent
                    base: row.blocked?ink.mix(ink.bg,ink.gold,.11):ink.tint
                    edge: row.blocked?ink.mix(ink.bg,ink.gold,.27):"transparent"
                    tip: row.blocked?ink.tip(qsTr("Raccourci indisponible"),"warn",text,qsTr("Déjà utilisé ou réservé par Windows. Cliquez pour changer de touche.")):text
                    onClicked: keys.keyboard(row.index) }
                Btn { x: parent.width-151; cy: 45; width: 96; text: qsTr("Changer"); onClicked: keys.keyboard(row.index) }
                Btn { x: parent.width-43; cy: 45; height: 36; glyphSize: 16; icon: "x"; variant: 3; tone: ink.muted; tip: qsTr("Retirer le raccourci"); available: !!keys.shortcuts[row.index]; onClicked: prefs.bind(row.index,"") }
                Hairline { x: 24; y: 90; width: parent.width-48 }
            }
        }
        Glyph { cx: 35; cy: 577; name: keys.conflicts?"warn":"info"; tone: keys.conflicts?ink.gold:ink.accent; d: 18 }
        Txt { objectName: "key-status"; x: 57; cy: 577; px: 16; weight: 600
            text: keys.conflicts>1?keys.conflicts+qsTr(" raccourcis indisponibles"):keys.conflicts?qsTr("Un raccourci indisponible"):
                  keys.pending?qsTr("Raccourci à vérifier"):qsTr("Touche Impr. écran indisponible ?") }
        Txt { x: 25; y: 608; width: parent.width-211; tone: ink.sub; lineHeight: 1.29; wrapMode: Text.Wrap
            text: keys.pending?qsTr("Enregistrez les réglages pour vérifier vos nouvelles touches."):
                  keys.conflicts && !(keys.conflicts===1 && keys.blocked[4] && keys.shortcuts[4]==="Print")?
                  qsTr("Libérez les touches signalées dans Windows ou vos autres applications, puis réessayez."):
                  qsTr("Si Windows utilise cette touche, libérez-la dans Accessibilité → Clavier, puis réessayez.") }
        Btn { x: parent.width-171; cy: 630; width: 146; text: qsTr("Réessayer"); icon: "refresh"; objectName: "key-retry"
              available: !keys.pending; onClicked: prefs.retryKey() }
    }
    Group {
        title: qsTr("Manette"); icon: "pad"
        x: keys.split+22; width: parent.width-x; height: parent.height
        Btn {
            objectName: "padMenu"
            x: parent.width-width-24; cy: 39; width: Math.min(249,parent.width-219); height: 36
            text: keys.device.name; caret: true; px: 14; alignLeft: true; inset: 30
            tip: keys.device.online?qsTr("Manette connectée"):qsTr("Manette déconnectée")
            onClicked: keys.choose(this)
            Rectangle { x: 14; y: 14; width: 8; height: 8; radius: 4; color: keys.device.online?ink.live:ink.quiet }
        }
        Pad {
            id: controller
            model: keys.selected
            x: parent.width/2-width/2; y: 213-height/2
            buttons: keys.device.replay | keys.device.screenshot
            Hit { anchors.topMargin: 13; anchors.bottomMargin: 12; tip: ink.tip(keys.device.name,"pad","",qsTr("Modifier les raccourcis de cette manette.")); onClicked: keys.assign(false) }
        }
        Txt { x: (parent.width-width)/2; cy: 351; tone: ink.sub; text: qsTr("Un bouton ou une combinaison pour chaque action.") }
        Txt { x: (parent.width-width)/2; cy: 375; tone: ink.sub; text: keys.device.count?qsTr("Chaque manette a ses propres raccourcis."):qsTr("Aucune manette détectée") }
        Hairline { x: 26; y: 408; width: parent.width-52 }
        Repeater {
            model: [qsTr("Sauvegarder le replay"),qsTr("Capture plein écran")]
            delegate: Item {
                id: binding
                required property string modelData
                required property int index
                readonly property int mask: index?keys.device.screenshot:keys.device.replay
                readonly property string combination: controller.describe(mask)
                width: parent.width; height: 125; y: 409+index*125
                Glyph { name: binding.index?"camera":"history"; d: 19; tone: ink.accent; cx: 36; cy: 40 }
                Txt { x: 58; cy: 40; weight: 600; px: 17; text: binding.modelData }
                Btn { id: combo; x: 26; cy: 85; width: Math.min(278,parent.width-218,Math.max(68,implicitWidth)); height: 38
                    variant: 2; text: binding.combination||qsTr("Non défini"); tip: text; onClicked: keys.assign(!!binding.index) }
                Txt { x: combo.x+combo.width+15; cy: 85; visible: combo.width<201 && !!binding.mask; tone: ink.muted; px: 14; text: binding.mask&(binding.mask-1)?"Combo":qsTr("Seul") }
                Btn { objectName: "padChange-"+binding.index; x: parent.width-180; cy: 85; width: 115; text: qsTr("Changer"); onClicked: keys.assign(!!binding.index) }
                Btn { x: parent.width-55; cy: 85; height: 38; glyphSize: 17; icon: "x"; variant: 3; tip: qsTr("Retirer le raccourci"); available: !!binding.mask; onClicked: prefs.bindPad(!!binding.index,0) }
                Hairline { x: 26; y: 124; width: parent.width-52; visible: !binding.index }
            }
        }
        Txt { x: 26; cy: 674; tone: ink.sub; text: qsTr("Capture immédiate, sans sélection de zone.") }
    }
}
