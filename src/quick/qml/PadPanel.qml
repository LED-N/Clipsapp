import QtQuick

DialogFrame {
    id: dialog
    objectName: "padPanel"
    property bool shot: false
    property string chosen: ""
    property string deviceId: ""
    property int buttons: -1
    property int other: 0
    property string help: ""
    property bool released: false
    property bool ready: false
    property var drafts: ({})
    property var editedDevices: ({})
    property var original: ({})
    readonly property var device: prefs.pad.devices.find(p=>p.id===deviceId) || Object.assign({},original,{online:false})
    readonly property int replay: shot?other:buttons
    readonly property int screenshot: shot?buttons:other
    readonly property int shared: buttons & other
    readonly property bool conflict: !!shared && (shared===buttons || shared===other)
    function impossible(mask) { return (mask&3)===3 || (mask&12)===12 }
    readonly property bool opposed: impossible(buttons) || impossible(other)
    readonly property int count: Math.max(0,buttons).toString(2).split("1").length-1
    readonly property bool exclusive: !!((buttons|other)&~(device.allowed||0))
    readonly property bool directOnly: !!(buttons&0x1fe00000) && !device.online
    readonly property bool valid: ready && !conflict && !opposed && !exclusive
    topOffset: 27; titleInset: 81; titleY: 45; titleSize: 26; headerEnd: 360
    title: qsTr("Raccourcis manette")
    panelWidth: 764; panelHeight: 778
    function remember() {
        if (!ready) return
        if (replay===original.replay && screenshot===original.screenshot) {
            delete drafts[deviceId]
            delete editedDevices[deviceId]
        } else {
            drafts[deviceId]={replay:replay,screenshot:screenshot}
            editedDevices[deviceId]=Object.assign({},original,{online:false})
        }
    }
    function loadDevice(entry) {
        if (!entry) return
        remember()
        if (ready && deviceId===entry.model && drafts[deviceId] && deviceId!==entry.id) {
            // The first physical connection claims the offline draft too.
            drafts[entry.id]=drafts[deviceId]
            delete drafts[deviceId]
            delete editedDevices[deviceId]
        }
        original=entry
        deviceId=entry.id
        chosen=entry.model
        const pair=drafts[entry.id] || entry
        buttons=shot?pair.screenshot:pair.replay
        other=shot?pair.replay:pair.screenshot
        help=""; released=false
    }
    function chooseDevice(owner) {
        // Keep a disconnected draft reachable, including conflicts that
        // still need to be fixed before the changes can be applied.
        remember()
        const devices=prefs.pad.devices.slice()
        for (const id of Object.keys(editedDevices))
            if (!devices.some(p=>p.id===id)) devices.push(editedDevices[id])
        ui.menu(owner,devices.map(p=>({text:p.name,icon:p.online?"pad":"",checked:p.id===deviceId})),
                i=>{ loadDevice(devices[i]); restartInput() },268)
    }
    function restartInput() {
        // A chord held while clicking between actions must first be released.
        prefs.learn(false); prefs.learn(true)
    }
    function chooseAction(next) {
        if (next===shot) return
        const previous=buttons
        buttons=other; other=previous
        shot=next
        help=""; released=false
        restartInput()
    }
    function apply() {
        remember()
        for (const id of Object.keys(drafts)) {
            const pair=drafts[id]
            const overlap=pair.replay & pair.screenshot
            if (impossible(pair.replay) || impossible(pair.screenshot) ||
                (overlap && (overlap===pair.replay || overlap===pair.screenshot))) {
                loadDevice(prefs.pad.devices.find(p=>p.id===id) || editedDevices[id])
                return
            }
        }
        if (prefs.bindPads(drafts,deviceId)) finish()
    }
    Component.onCompleted: {
        const initial=buttons
        const devices=prefs.pad.devices
        const entry=devices.find(p=>p.id===deviceId) || devices.find(p=>p.model===chosen) || prefs.pad
        loadDevice(entry)
        if (initial>=0) buttons=initial
        ready=true
        prefs.learn(true)
    }
    Component.onDestruction: prefs.learn(false)
    Connections {
        target: prefs
        function onPadChanged() {
            if (!dialog.ready || !studio.visible || (prefs.livePreviews && !studio.active)) return
            const current=prefs.pad.active
            if (!current || dialog.deviceId===current) return
            dialog.loadDevice(prefs.pad.devices.find(p=>p.id===current))
        }
        function onPadInput(mask,up) {
            if (!mask || !dialog.ready) return
            const current=prefs.pad.active
            if (current && current!==dialog.deviceId)
                dialog.loadDevice(prefs.pad.devices.find(p=>p.id===current))
            dialog.buttons=mask
            dialog.released=up
            dialog.help=""
            if (up) prefs.learn(true)
        }
    }
    Rectangle { x: 25; y: 27; width: 40; height: 40; radius: ink.radius; color: ink.tint
        Glyph { cx: 20; cy: 20; d: 23; tone: ink.accent; name: "pad" } }
    Btn {
        objectName: "padDevice"
        x: parent.width-width-82; cy: 45; width: 256; height: 40
        text: dialog.device.name||""; alignLeft: true; inset: 30; caret: true
        tip: dialog.device.online?qsTr("Manette connectée"):qsTr("Manette déconnectée")
        onClicked: dialog.chooseDevice(this)
        Rectangle { x: 14; y: 16; width: 8; height: 8; radius: 4; color: dialog.device.online?ink.live:ink.quiet }
    }
    Repeater {
        model: [qsTr("Sauvegarder le replay"),qsTr("Capture plein écran")]
        delegate: Rectangle {
            id: category
            required property int index
            required property string modelData
            readonly property bool selected: dialog.shot===!!index
            readonly property string combination: pad.describe(index?dialog.screenshot:dialog.replay)||qsTr("Non défini")
            x: 33+index*(width+12); y: 89; height: 69; width: (parent.width-78)/2; radius: ink.radius
            color: selected?ink.tint:selectArea.hover?ink.pan:"transparent"
            border.width: 1; border.color: selected?ink.accent:ink.line
            Glyph { cx: 27; cy: 34; d: 20; tone: category.selected?ink.accent:ink.sub; name: category.index?"camera":"history" }
            Txt { x: 50; cy: 22; width: parent.width-63; weight: 600; px: 16; text: category.modelData }
            Txt { x: 50; cy: 46; width: parent.width-63; tone: category.selected?ink.accent:ink.sub; text: category.combination; px: 14 }
            Hit {
                id: selectArea
                objectName: "padAction-"+category.index
                tip: category.combination
                accessible: category.modelData+" · "+category.combination
                onClicked: dialog.chooseAction(!!category.index)
            }
        }
    }
    Pad {
        id: pad
        objectName: "interactivePad"
        x: parent.width/2-width/2; y: 366-height/2
        interactive: true; model: dialog.chosen; buttons: dialog.buttons
        onToggle: bit=>{ dialog.help=""; dialog.buttons^=bit; dialog.released=false }
        onAuxiliary: name=>{ dialog.help=qsTr("Ce bouton système n’est pas transmis par XInput.") }
    }
    Txt { x: (parent.width-width)/2; cy: 573; small: true; tone: ink.accent
        text: !dialog.buttons?qsTr("Aucun bouton"):dialog.count===1?qsTr("Bouton seul"):dialog.count+qsTr(" boutons simultanés") }
    Txt { x: 39; width: parent.width-78; cy: 613; px: dialog.count>11?14:dialog.count>6?18:26; weight: 700
        horizontalAlignment: Text.AlignHCenter; text: pad.describe(dialog.buttons)||qsTr("À définir"); minimumPixelSize: 12; fontSizeMode: Text.HorizontalFit }
    Txt {
        x: 33; cy: 654; width: parent.width-66; horizontalAlignment: Text.AlignHCenter
        tone: dialog.conflict || dialog.opposed || dialog.exclusive?ink.red:(dialog.help || dialog.directOnly)?ink.gold:ink.sub
        text: dialog.opposed?qsTr("Deux directions opposées ne peuvent pas être pressées ensemble."):
              dialog.conflict?qsTr("Cette combinaison chevauche le raccourci de l’autre action."):
              dialog.exclusive?qsTr("Cette manette ne prend pas en charge les boutons choisis."):
              dialog.help?dialog.help:dialog.directOnly?qsTr("Ce raccourci nécessite une Steam Controller détectée directement par Windows."):dialog.shot?qsTr("Capture immédiate de tout l’écran, sans sélection de zone."):qsTr("Enregistre les dernières secondes du replay dans la bibliothèque.")
    }
    Hairline { x: 33; y: 685; width: parent.width-66 }
    Btn { objectName: "padClear"; x: 31; cy: 730; width: 137; height: 43; variant: 3; text: qsTr("Effacer"); icon: "undo"
          available: dialog.buttons>0; onClicked: {dialog.buttons=0; dialog.help=""; dialog.restartInput()} }
    Btn { x: parent.width-362; cy: 730; width: 131; height: 43; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn {
        x: parent.width-215; cy: 730; width: 181; height: 43
        objectName: "padApply"
        variant: dialog.valid?1:0; available: dialog.valid; icon: "check"; text: qsTr("Appliquer")
        onClicked: dialog.apply()
    }
}
