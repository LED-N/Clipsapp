import QtQuick

DialogFrame {
    id: dialog
    objectName: "sourcePanel"
    property int row: -1
    readonly property var src: studio.profile.sources[row]||{}
    readonly property var lanes: studio.profile.tracks
    readonly property var devices: prefs.devices
    readonly property var kinds: ["microphone","application","applicationMix","output"]
    readonly property var kindsText: ["Microphone",qsTr("Application"),qsTr("Applications hors exclusions"),qsTr("Sortie audio")]
    readonly property bool automatic: kind==="applicationMix"
    readonly property bool application: kind==="application"
    readonly property bool compact: row<0 && application
    readonly property var gameMix: studio.profile.sources.find(s=>s.kind==="applicationMix" && s.enabled) ||
                                   studio.profile.sources.find(s=>s.kind==="applicationMix")
    readonly property string gameName: lanes.find(t=>t.id===gameMix?.trackId)?.name||qsTr("Jeu")
    readonly property bool globalExclusion: gameMix?.excludeSeparateApplications??true
    readonly property bool manualExclusion: !!target && !!gameMix?.excludedApplications?.some(p=>pathKey(p)===pathKey(target))
    property int mixPolicy: src.excludeFromMix===undefined?-1:src.excludeFromMix?1:0
    readonly property bool excluded: manualExclusion || (mixPolicy<0?globalExclusion:mixPolicy===1)
    property bool choseTrack: false
    function pathKey(p) { return (p||"").replace(/\\/g,"/").toLowerCase() }
    property string kind: src.kind || "application"
    property string target: src.targetId || ""
    property string targetName: src.targetLabel || ""
    property string laneId: src.trackId || lanes[0]?.id || ""
    property bool use: row<0 || !!src.enabled
    property bool exclude: src.excludeSeparateApplications??true
    property var skip: src.excludedApplications || []
    property int gain: prefs.captureInfo.volume[lanes.findIndex(t=>t.id===laneId)]??100
    property bool askRemove: false
    readonly property var choices: {
        const d=devices[kind]||[]
        if (automatic) return []
        if (!application) return [{id:"@default",text:kind==="output"?qsTr("Sortie par défaut"):qsTr("Microphone par défaut")}].concat(d.filter(a=>a.id!=="@default"))
        const ids=d.map(a=>a.id)
        return d.concat((devices.running||[]).filter(a=>!ids.includes(a.id)))
    }
    function select(i) {
        if (kind===kinds[i]) return
        kind=kinds[i]
        if (row<0) entry.text=""
        target=automatic?"@applications":application?"":"@default"
        targetName=automatic?kindsText[i]:application?"":choices[0].text
        if (!entry.text.trim()) entry.text=automatic?qsTr("Jeu"):application?"":kindsText[i]
    }
    function chooseTarget(id,label,skipIt) {
        if (!id) return
        if (skipIt) {
            if (!skip.some(path=>pathKey(path)===pathKey(id))) skip=skip.concat([id])
            return
        }
        target=id; targetName=label||id.replace(/\\/g,"/").split("/").pop()
        const stem=targetName.replace(/\.exe$/i,"")
        if (!entry.text.trim() || compact) entry.text=stem
        if (compact && !choseTrack) {
            const i=lanes.findIndex(t=>t.name.toLowerCase()===stem.toLowerCase())
            laneId=lanes[i]?.id||""
            gain=prefs.captureInfo.volume[i]??100
        }
        use=true
    }
    function addTarget(owner,skipIt=false) {
        const options=()=> (skipIt?(devices.running||[]):choices).map(a=>({
            id:a.id,text:a.text,tip:a.id,checked:skipIt?skip.includes(a.id):target===a.id
        }))
        if (application || skipIt) {
            prefs.scan()
            ui.menu(owner,options,item=>chooseTarget(item.id,item.text,skipIt),443)
        } else {
            const list=options()
            ui.menu(owner,list,i=>chooseTarget(list[i].id,list[i].text,false),430)
        }
    }
    Timer {
        repeat: true; interval: 3000
        running: dialog.visible && (dialog.application || dialog.automatic) && studio.active && studio.visibility!==Window.Minimized
        triggeredOnStart: true
        onTriggered: prefs.scan()
    }
    function submit() {
        if (studio.capture.busy) return
        const name=compact?targetName.replace(/\.exe$/i,""):entry.text.trim()||targetName
        const track=lanes.findIndex(t=>t.id===laneId)
        const volume=gain
        const ok=prefs.saveSource(row,{kind:kind,name:name,targetId:target,targetLabel:targetName,trackId:laneId,
                                enabled:use,mixPolicy:mixPolicy,excludedApplications:skip,excludeSeparateApplications:exclude})
        if (!ok) return
        prefs.mix(track<0?studio.profile.tracks.length-1:track,volume)
        finish()
    }
    drawer: true; headerEnd: compact?88:131; panelWidth: 703; panelHeight: automatic?828:746
    title: row<0?qsTr("Configurer une source"):qsTr("Modifier la source")
    Hairline { x: 34; y: dialog.compact?112:106; width: parent.width-68 }
    Btn { visible: !dialog.application && !dialog.automatic; x: parent.width-118; cy: 55; height: 36; variant: 3; icon: "refresh"; tip: qsTr("Actualiser les périphériques"); available: !prefs.discovering; onClicked: prefs.scan() }
    Txt { x: 34; cy: dialog.compact?169:161; text: qsTr("Type de source"); px: 16; weight: 600 }
    Choice {
        objectName: "sourceKind"; x: 300; cy: dialog.compact?169:161; width: parent.width-337; height: 42; options: dialog.kindsText
        current: dialog.kinds.indexOf(dialog.kind)
        onPicked: i=>dialog.select(i)
    }
    SetRow { visible: !dialog.compact; cy: 228; inset: 34; label: qsTr("Nom") }
    Entry { id: entry; visible: !dialog.compact; x: 300; cy: 228; width: parent.width-337; text: dialog.src.name||""; lengthLimit: 64; placeholder: qsTr("Ex. Discord") }
    Txt { x: 34; cy: dialog.compact?250:295; px: 16; weight: 600; text: dialog.automatic?qsTr("Applications exclues"):dialog.application?qsTr("Application"):qsTr("Périphérique") }
    Btn {
        id: sourceTarget; objectName: "sourceTarget"; x: 300; cy: dialog.compact?250:295; width: parent.width-337-(dialog.application||dialog.automatic?102:0); height: 42; alignLeft: true; caret: true
        text: dialog.automatic ? qsTr("Ajouter une exclusion")
              : !dialog.application && dialog.target==="@default" ? dialog.choices[0].text
              : dialog.targetName || qsTr("Choisir…")
        tip: dialog.automatic?qsTr("Exclure une application"):dialog.target
        onClicked: dialog.addTarget(this,dialog.automatic)
    }
    Btn {
        x: sourceTarget.x+sourceTarget.width+9; cy: sourceTarget.cy; height: 42
        visible: dialog.application || dialog.automatic
        icon: "folder"; tip: qsTr("Parcourir les applications…"); objectName: "browseApplications"
        onClicked: dialog.chooseTarget(prefs.locateApplication(),"",dialog.automatic)
    }
    Btn {
        x: sourceTarget.x+sourceTarget.width+60; cy: sourceTarget.cy; height: 42
        visible: dialog.application || dialog.automatic
        icon: "refresh"; tip: qsTr("Actualiser les applications"); available: !prefs.discovering
        onClicked: prefs.scan()
    }
    Item {
        x: 34; y: 324; width: parent.width-68; height: 80; visible: dialog.automatic
        ListView {
            id: excluded
            anchors.fill: parent; clip: true; model: dialog.skip; boundsBehavior: Flickable.StopAtBounds
            delegate: Item {
                id: excludedRow
                required property string modelData
                required property int index
                width: excluded.width; height: 38
                Txt { x: 12; cy: 19; width: parent.width-62; text: excludedRow.modelData; elide: Text.ElideLeft; px: 14; tone: ink.sub }
                Btn { x: parent.width-45; cy: 19; icon: "x"; variant: 3; height: 33; tip: qsTr("Retirer des exclusions"); onClicked: dialog.skip=dialog.skip.filter((s,i)=>i!==excludedRow.index) }
            }
        }
        ScrollThumb { view: excluded }
        Txt { x: 8; cy: 37; tone: ink.muted; text: qsTr("Aucune exclusion manuelle."); visible: !dialog.skip.length }
    }
    Item {
        width: parent.width; height: 444; y: dialog.compact?292:dialog.automatic?404:323
        Txt { x: 34; cy: 39; text: qsTr("Piste de destination"); px: 16; weight: 600 }
        Choice { objectName: "sourceLane"; x: 300; cy: 39; width: parent.width-337; height: 42
            options: dialog.lanes.map((t,i)=>({text:String(i+1).padStart(2,"0")+"  ·  "+t.name,dot:ink.track(i)})).concat([{text:qsTr("Créer une piste avec ce nom"),icon:"plus"}])
            current: dialog.laneId?dialog.lanes.findIndex(t=>t.id===dialog.laneId):dialog.lanes.length
            onPicked: i=>{ dialog.choseTrack=true; dialog.laneId=dialog.lanes[i]?.id||""; dialog.gain=prefs.captureInfo.volume[i]??100 } }
        Txt { x: 34; cy: dialog.compact?120:106; text: qsTr("Volume de lecture"); px: 16; weight: 600 }
        Entry {
            id: level; objectName: "sourceLevel"
            visible: dialog.compact
            x: 300; cy: 120; width: parent.width-337; height: 42
            text: String(dialog.gain); lengthLimit: 3
            validator: IntValidator { bottom: 0; top: 200 }
            tip: ink.tip(qsTr("Volume de la piste"),"speaker","",qsTr("Saisissez un niveau de 0 à 200 % ou choisissez une valeur."))
            onEdited: v=>{ if (v.length && Number(v)<=200) dialog.gain=Number(v) }
            onFinished: text=Qt.binding(()=>String(dialog.gain))
            onAccepted: dialog.forceActiveFocus()
            Txt { x: level.input.x+level.input.contentWidth+6; cy: 21; text: "%"; weight: 600; tone: ink.sub; visible: !!level.text }
            Btn {
                objectName: "sourceLevels"
                x: parent.width-42; cy: 21; height: 38; icon: "down"; variant: 3; tip: qsTr("Choisir un niveau")
                onClicked: {
                    const values=[0,25,50,75,90,100,110,125,150,175,200]
                    ui.menu(level,values.map(v=>({text:v+qsTr(" %"),checked:v===dialog.gain})),i=>dialog.gain=values[i],level.width)
                }
            }
        }
        SliderBar { visible: !dialog.compact; x: 294; cy: 106; width: parent.width-398; value: dialog.gain; high: 200; onMoved: v=>dialog.gain=v }
        Txt { visible: !dialog.compact; cy: 106; x: parent.width-width-34; text: dialog.gain+qsTr(" %"); tone: ink.accent; weight: 600 }
        SetRow { visible: !dialog.compact; cy: 169; inset: 34; label: qsTr("Source active"); check: dialog.use; onFlipped: v=>dialog.use=v }
        Txt { x: 34; cy: dialog.compact?201:216; width: 250; visible: dialog.application; text: qsTr("Exclure de la piste ")+dialog.gameName; px: 16; weight: 600 }
        Choice {
            objectName: "sourceExclusion"
            visible: dialog.application
            x: 300; cy: dialog.compact?201:216; width: parent.width-337; height: 42
            available: !!dialog.gameMix && !dialog.manualExclusion
            options: [qsTr("Suivre le réglage général  ·  ")+(dialog.globalExclusion?qsTr("Oui"):qsTr("Non")),qsTr("Non"),qsTr("Oui")]
            current: dialog.mixPolicy+1
            text: !dialog.gameMix?qsTr("Aucune piste automatique"):dialog.manualExclusion?qsTr("Oui  ·  Exclusion manuelle"):dialog.excluded?qsTr("Oui"):qsTr("Non")
            tip: dialog.manualExclusion?qsTr("Retirez cette exclusion dans la source des applications pour la modifier."):
                !dialog.gameMix?qsTr("Ajoutez une source « Applications hors exclusions »."):dialog.mixPolicy<0?qsTr("Suit le réglage général de la piste."):qsTr("Choix propre à cette application.")
            onPicked: i=>dialog.mixPolicy=i-1
        }
        SetRow { cy: 216; inset: 34; label: qsTr("Exclure les applications sur d’autres pistes"); check: dialog.exclude; visible: dialog.automatic; onFlipped: v=>dialog.exclude=v }
        Txt { x: 34; y: dialog.compact?279:246; px: dialog.compact?16:15; width: parent.width-68; wrapMode: Text.Wrap
            readonly property bool duplicate: dialog.application && !!dialog.target && dialog.use && !!dialog.gameMix?.enabled && !dialog.excluded
            tone: duplicate?ink.gold:ink.sub
            text: duplicate?qsTr("Cette application risque d’être capturée deux fois, dans le mixage du jeu et sur sa propre piste."):
                  dialog.application?qsTr("La liste s’actualise automatiquement. Recherchez un nom ou choisissez un fichier .exe."):qsTr("Les sources réunies sur une même piste ne pourront plus être séparées.") }
        Btn { x: dialog.compact?35:34; cy: dialog.compact?389:351; width: dialog.compact?197:140; height: 40; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
        Btn { x: 185; cy: 351; width: 145; text: dialog.askRemove?qsTr("Confirmer"):qsTr("Supprimer"); variant: dialog.askRemove?4:3; visible: dialog.row>=0; tone: ink.red
            onClicked: { if (!dialog.askRemove) dialog.askRemove=true; else if (!studio.capture.busy) { prefs.removeSource(dialog.row); dialog.finish() } } }
        Btn { objectName: "sourceApply"; x: parent.width-339; cy: dialog.compact?389:351; height: 50; width: 302; text: dialog.row<0?qsTr("Ajouter à la piste"):qsTr("Appliquer"); icon: "check"; variant: 1; available: !studio.capture.busy && (!dialog.compact || (!!dialog.target && level.input.acceptableInput)); onClicked: dialog.submit() }
    }
}
