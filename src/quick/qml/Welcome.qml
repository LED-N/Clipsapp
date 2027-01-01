import QtQuick

Rectangle {
    id: welcome
    color: ink.bg
    readonly property var profile: studio.profile
    readonly property var settings: studio.options
    readonly property var video: profile.video
    readonly property bool locked: !!studio.capture.busy
    property bool startReplay: false
    readonly property real split: Math.max(769,width*.5275)
    readonly property real base: Math.min(1,height/1000)
    readonly property var audio: profile.sources.filter(s=>s.enabled).map(s=>s.name)
    readonly property string source: (prefs.devices.video||[]).find(t=>t.id===video.targetId)?.text || video.targetLabel ||
                                     (prefs.discovering?qsTr("Détection…"):qsTr("Sélectionner un écran"))
    readonly property var labels: [source,video.height+"p   ·   "+video.fps+qsTr(" i/s   ·   ")+(video.encoder==="auto"?"Auto":video.encoder.toUpperCase()),
        profile.replay.durationSeconds+qsTr(" secondes"),audio.length?audio.join(", "):qsTr("Sans piste audio"),prefs.captureInfo.folder]
    function requestLeave(dest,detail) {
        if (!studio.dirty || dest===6) return true
        ui.openSheet("PendingPanel",{destination:dest,detail:detail})
        return false
    }
    function choose(owner,i) {
        if (i===0) {
            const video=prefs.devices.video
            ui.menu(owner,video.map(t=>({text:t.text,checked:t.id===welcome.video.targetId})).concat([{text:qsTr("Actualiser"),icon:"refresh"}]),
                k=>{ if (k===video.length) prefs.scan(); else prefs.set("target",video[k].id) },480)
        } else if (i===1) {
            ui.menu(owner,[qsTr("1080p  ·  30 i/s  ·  Léger"),qsTr("1080p  ·  60 i/s  ·  Équilibré"),qsTr("1440p  ·  60 i/s  ·  Haut"),qsTr("2160p  ·  60 i/s  ·  Haut"),qsTr("Plus de choix…")],k=>{
                if (k===4) { ui.go(6); return }
                prefs.set("resolution",[1080,1080,1440,2160][k]); prefs.set("fps",k===0?30:60)
                prefs.set("preset",["light","balanced","high","high"][k])
            },410)
        } else if (i===2) {
            const times=[15,30,60,90,120,180,300,600]
            ui.menu(owner,times.map(n=>({text:n+qsTr(" secondes"),checked:profile.replay.durationSeconds===n})),k=>prefs.set("duration",times[k]),410)
        } else if (i===3) {
            const inputs=profile.sources
            const list=inputs.map(s=>({text:s.name,checked:s.enabled}))
            list.push({text:qsTr("Configurer les pistes…"),icon:"settings"})
            ui.menu(owner,list,k=>{
                if (k===inputs.length) ui.go(6,1)
                else if (!inputs[k].targetId && inputs[k].kind!=="applicationMix") ui.openSheet("SourcePanel",{row:k})
                else prefs.enableSource(k,!inputs[k].enabled)
            },410)
        } else prefs.chooseFolder()
    }
    function submit() {
        if (startReplay && !video.targetId) { studio.notice(qsTr("Source requise"),qsTr("Choisissez un écran ou une fenêtre."),"warn"); return }
        if (!studio.saveConfig(false)) return
        const start=startReplay && !studio.capture.busy
        ui.go(0,0,true)
        if (start) studio.toggleReplay()
    }
    Component.onCompleted: prefs.observe(5)
    Component.onDestruction: prefs.observe(-1)
    Item {
        x: welcome.split; width: parent.width-x; height: parent.height; clip: true
        Image {
            source: "qrc:/temple.jpg"
            width: Math.max(parent.width,parent.height*16/9)*1.08; height: width*9/16
            x: (parent.width-width)*.56; y: (parent.height-height)/2
        }
    }
    MouseArea { width: parent.width; height: 110; onPressed: studio.windowAction("move"); onDoubleClicked: studio.windowAction("max") }
    Btn { x: parent.width-68; cy: 42; height: 37; icon: "x"; base: ink.alpha(ink.bg,.8); tip: qsTr("Fermer"); onClicked: studio.windowAction("close") }
    Item {
        x: (welcome.split-686*welcome.base)/2; y: (parent.height-1000*welcome.base)/2; height: 1000; width: 660
        scale: welcome.base; transformOrigin: Item.TopLeft
        Glyph { cx: 24; cy: 96; name: "logo"; d: 48; tone: ink.accent }
        Txt { id: brand; x: 66; cy: 95; px: 30; weight: 700; text: studio.title }
        Txt { x: brand.x+brand.width+16; cy: 99; small: true; tone: ink.accent; text: "v"+studio.version }
        Txt { cy: 214; small: true; tone: ink.accent; text: studio.firstLaunch?qsTr("Première ouverture"):qsTr("Bienvenue") }
        Txt { cy: 282; px: 48; weight: 700; text: qsTr("Vos clips, sur votre PC.") }
        Txt { cy: 342; px: 18; tone: ink.sub; text: qsTr("Choisissez ce que Clipsapp doit garder après votre prochaine partie.") }
        Repeater {
            model: ["Source",qsTr("Qualité"),qsTr("Durée du replay"),qsTr("Pistes audio"),qsTr("Bibliothèque")]
            delegate: Item {
                id: row
                required property int index
                required property string modelData
                y: 412+index*75; height: 40; width: parent.width
                Txt { cy: 20; px: 17; weight: 600; text: row.modelData }
                Btn { x: 249; width: 410; cy: 20; text: welcome.labels[row.index]; caret: true; alignLeft: true; tip: text
                    available: !welcome.locked||row.index===4; onClicked: welcome.choose(this,row.index) }
            }
        }
        Txt { cy: 834; px: 16; weight: 600; text: welcome.locked?qsTr("Capture en cours"):qsTr("Démarrer le replay maintenant") }
        Toggle { cx: 319; cy: 834; visible: !welcome.locked; checked: welcome.startReplay; tip: qsTr("Démarrer le replay à la fin de la configuration"); onFlipped: v=>welcome.startReplay=v }
        Btn { x: 370; cy: 835; width: 290; height: 54; variant: 1; text: qsTr("Ouvrir la bibliothèque"); icon: "arrow"; angle: 45; px: 17; onClicked: welcome.submit() }
        Txt { cy: 919; tone: ink.muted; text: qsTr("Ces réglages restent modifiables à tout moment.") }
        Btn { x: 460; cy: 919; width: 199; text: qsTr("Tous les réglages"); icon: "settings"; variant: 3; onClicked: ui.go(6) }
    }
}
