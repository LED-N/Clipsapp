import QtQuick

Item {
    id: graph
    readonly property var sources: studio.profile.sources
    readonly property var tracks: studio.profile.tracks
    readonly property var volumes: prefs.captureInfo.volume
    readonly property var autoSource: sources.find(s=>s.kind==="applicationMix" && s.enabled) || sources.find(s=>s.kind==="applicationMix")
    readonly property int exceptions: sources.filter(s=>s.kind==="application" && s.excludeFromMix!==undefined).length
    readonly property int actives: sources.filter(s=>s.enabled).length
    readonly property real sourceX: 419+(width-1147)*.45
    readonly property real trackX: sourceX+268+(width-1147)*.1
    readonly property real centre: (sourceX+trackX)/2
    readonly property bool observing: visible && studio.active && studio.visible && studio.visibility!==Window.Minimized && ui.page===6 && ui.detail===1
    readonly property var levels: observing?prefs.levels:({})
    Component.onCompleted: Qt.callLater(startMonitor)
    function startMonitor() { if (observing) prefs.observeAudio(true,locked) }
    onObservingChanged: prefs.observeAudio(observing,locked)
    onLockedChanged: if (observing) prefs.observeAudio(true,locked)
    Component.onDestruction: prefs.observeAudio(false,false)
    function signalAt(i) {
        const source=sources[i]
        return source?.enabled?levels[source.id]:null
    }
    readonly property bool locked: studio.capture.busy
    property int dragging: -1
    property int candidate: -1
    property real dragX
    property real dragY
    property var memory: ({})
    readonly property var routes: sources.map(s=>tracks.findIndex(t=>t.id===s.trackId))
    readonly property var inputs: tracks.map((t,i)=>sources.map((s,row)=>row).filter(n=>routes[n]===i))
    readonly property int stride: Math.max(158,Math.max(1,...inputs.map(a=>a.length))*22+38)
    function mid(i) { return 81+i*stride }
    function number(i) { return String(i+1).padStart(2,"0") }
    function dest(i) { return i<0?qsTr("Sans piste"):qsTr("Piste ")+number(i)+"   "+(tracks[i]?.name||"") }
    function sourceName(s) {
        if (!s) return ""
        if (s.kind==="application" && s.targetLabel) return s.targetLabel
        if (s.kind==="microphone" && s.targetId==="@default" && (s.name==="Micro" || s.name==="Mic")) return qsTr("Microphone par défaut")
        if (s.kind==="applicationMix" && (s.name==="Jeu" || s.name==="Game")) return qsTr("Audio des jeux")
        return s.name
    }
    function sourceType(s) {
        if (!s) return ""
        if (!s.enabled) return qsTr("Désactivée")
        if (s.kind==="applicationMix") return qsTr("Applications hors exclusions")
        if (s.kind==="application") return qsTr("Application")
        if (s.kind==="output") return qsTr("Sortie audio")
        return s.targetId==="@default"?qsTr("Entrée système"):s.targetLabel
    }
    function openRoute(owner,idx) {
        if (locked) return
        const options=tracks.map((t,i)=>({text:dest(i),dot:ink.track(i),checked:routes[idx]===i}))
        options.push({text:qsTr("Ajouter une piste"),icon:"plus"})
        ui.menu(owner,options,i=>{
            if (i===tracks.length) graph.lane(-1)
            else prefs.route(idx,i)
        },274,null,qsTr("Piste de destination"))
    }
    function editSource(idx) {
        if (!locked) ui.openSheet("SourcePanel",{row:idx})
    }
    function lane(idx) {
        ui.openSheet("NamePanel",{title:idx<0?qsTr("Ajouter une piste"):qsTr("Renommer la piste"),label:qsTr("Nom de la piste"),limit:56,value:tracks[idx]?.name||"",
            callback:name=>prefs.track(idx,name)})
    }
    function laneMenu(owner,i) {
        ui.menu(owner,[{text:qsTr("Renommer"),icon:"edit",disabled:locked},{text:qsTr("Supprimer"),icon:"trash",danger:true,disabled:locked || !!inputs[i].length,tip:inputs[i].length?qsTr("Réaffectez les sources de cette piste."):""}],
                n=>{ if (n) prefs.removeTrack(i); else lane(i) },197)
    }
    function mute(i) {
        const name=tracks[i].id
        if (volumes[i]) { memory[name]=volumes[i]; prefs.mix(i,0) }
        else prefs.mix(i,memory[name]||100)
    }
    function drag(item,x,y) {
        const pt=item.mapToItem(board,x,y)
        dragX=Math.max(centre+82,Math.min(width-10,pt.x))
        dragY=Math.max(9,Math.min(board.height-9,pt.y))
        const j=Math.round((dragY-mid(0))/stride)
        candidate=pt.x>trackX-68 && j>=0 && j<tracks.length && Math.abs(mid(j)-dragY)<=stride*.5 ? j : -1
    }
    function release() {
        const i=dragging, j=candidate
        dragging=candidate=-1
        if (i>=0 && j>=0 && !locked) prefs.route(i,j)
    }
    function cancel() { dragging=candidate=-1 }
    function stepBack() {
        if (dragging<0) return false
        cancel()
        return true
    }
    function endpoint(idx,target) {
        const joined=inputs[target]||[]
        return mid(target)+(joined.indexOf(idx)-(joined.length-1)/2)*Math.min(28,(stride-50)/Math.max(1,joined.length-1))
    }
    Txt { x: 5; cy: 13; small: true; text: "Sources" }
    Txt { x: graph.sourceX-width-8; cy: 13; px: 14; tone: ink.muted; text: graph.actives+" / "+graph.sources.length+qsTr(" actives") }
    Txt { x: graph.centre-width/2; cy: 13; small: true; text: qsTr("Routage") }
    Txt { x: graph.trackX+5; cy: 13; small: true; text: qsTr("Pistes du clip") }
    Txt { x: parent.width-width-7; cy: 13; px: 14; tone: ink.muted; text: "Volume" }
    Flickable {
        id: viewport
        x: -9; y: 38; width: parent.width+22; height: parent.height-216
        clip: true; contentHeight: board.height; boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: graph.dragging<0
        Item {
            id: board
            x: 9; width: graph.width; height: Math.max(viewport.height,Math.max(graph.sources.length,graph.tracks.length)*graph.stride+5)
            Txt { x: 12; cy: 84; text: qsTr("Ajoutez une source pour capter du son."); tone: ink.sub; visible: !graph.sources.length }
            Txt { x: graph.trackX+12; cy: 84; text: qsTr("Créez une piste pour y réunir vos sources."); tone: ink.sub; visible: !graph.tracks.length }
            Repeater {
                model: graph.routes.length
                delegate: Cable {
                    required property int index
                    readonly property int dest: graph.routes[index]??0
                    bend: graph.centre+64
                    fromX: graph.sourceX; fromY: graph.mid(index)
                    toX: graph.dragging===index?graph.dragX:graph.trackX
                    toY: graph.dragging===index?graph.dragY:graph.endpoint(index,dest)
                    active: !!graph.sources[index]?.enabled
                    tone: active?ink.track(dest):ink.border
                    flying: graph.dragging===index
                    z: flying?6:1
                }
            }
            Repeater {
                model: graph.sources.length
                delegate: Panel {
                    id: source
                    required property int index
                    readonly property var src: graph.sources[index]||{}
                    readonly property int dest: graph.routes[index]??0
                    readonly property color tone: src.enabled?ink.track(dest):ink.muted
                    readonly property color glyph: src.enabled?ink.track(index):ink.muted
                    width: graph.sourceX; height: 130; radius: 19; z: 2; y: graph.mid(index)-65
                    gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: ink.mix(ink.soft,ink.track(source.index),.046) }
                        GradientStop { position: 1; color: ink.soft } }
                    Rectangle { x: 21; y: 19; width: 45; height: 45; radius: 13; color: ink.mix(ink.bg,source.glyph,.13)
                        Glyph { cx: 22.5; cy: 22.5; d: 23; tone: source.glyph; name: ({applicationMix:"pad",microphone:"mic",application:"phones",output:"speaker"})[source.src.kind]||"app" } }
                    Txt { x: 81; cy: 30; px: 17; weight: 650; text: graph.sourceName(source.src); tone: source.src.enabled?ink.text:ink.sub; width: parent.width-165 }
                    Txt { x: 81; cy: 53; px: 14; text: graph.sourceType(source.src)||""; tone: ink.muted; width: parent.width-165 }
                    Toggle { cx: parent.width-47; cy: 41; checked: !!source.src.enabled; enabled: !graph.locked; tip: (checked?qsTr("Désactiver "):qsTr("Activer "))+source.src.name; onFlipped: v=>prefs.enableSource(source.index,v) }
                    Btn { x: 20; cy: 94; width: 131; height: 37; px: 14; icon: "settings"; text: qsTr("Modifier"); variant: 3; available: !graph.locked; onClicked: graph.editSource(source.index) }
                    Btn {
                        objectName: "routeSource"+source.index
                        x: parent.width-218; cy: 94; width: 190; height: 38; px: 14; alignLeft: true; inset: 35; caret: true
                        text: graph.dest(source.dest); tone: source.tone; available: !graph.locked
                        base: ink.mix(ink.bg,tone,.075); edge: ink.mix(ink.bg,tone,.2)
                        tip: qsTr("Piste de destination"); onClicked: graph.openRoute(this,source.index)
                        Rectangle { x: 15; y: 15; width: 9; height: 9; radius: 5; color: source.tone }
                    }
                    Socket { x: parent.width-9; y: 56; tone: source.tone }
                }
            }
            Repeater {
                model: graph.tracks.length
                delegate: Panel {
                    id: lane
                    required property int index
                    readonly property var track: graph.tracks[index]||{}
                    readonly property var inputs: graph.inputs[index]||[]
                    readonly property int count: inputs.filter(i=>graph.sources[i]?.enabled).length
                    readonly property int level: graph.volumes[index]??100
                    readonly property color pigment: ink.track(index)
                    readonly property color tone: count && level?pigment:ink.muted
                    x: graph.trackX; width: parent.width-x; height: graph.stride-28; z: 2; y: graph.mid(index)-height/2; radius: 19
                    border.color: graph.candidate===index?pigment:ink.line; border.width: graph.candidate===index?2:1
                    gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: ink.mix(ink.soft,lane.pigment,graph.candidate===lane.index?.14:.049) }
                        GradientStop { position: 1; color: ink.soft } }
                    Item {
                        width: parent.width; height: 130; anchors.verticalCenter: parent.verticalCenter
                        Rectangle { x: 25; y: 21; width: 40; height: 36; radius: 10; color: ink.mix(ink.bg,lane.pigment,.105)
                            Txt { anchors.centerIn: parent; px: 15; mono: true; weight: 700; text: graph.number(lane.index); tone: lane.pigment } }
                        Txt { x: 78; cy: 30; px: 18; weight: 650; text: lane.track.name||""; width: parent.width-335 }
                        Txt { x: 78; cy: 53; px: 13; tone: ink.muted; text: lane.count?lane.count+(lane.count===1?" source":" sources"):qsTr("Aucun signal") }
                        Item {
                            x: 18; y: 13; width: parent.width-286; height: 59
                            Hit { tip: ink.tip(lane.track.name||qsTr("Piste"),"wave","",qsTr("Renommer ou supprimer cette piste.")); onClicked: graph.laneMenu(this,lane.index) }
                        }
                        Meter {
                            x: parent.width-249; y: 28; width: 217; tone: lane.pigment
                            // Show the strongest routed input per channel, before playback gain.
                            leftLevel: lane.inputs.reduce((v,i)=>Math.max(v,graph.signalAt(i)?.x||0),0)
                            rightLevel: lane.inputs.reduce((v,i)=>Math.max(v,graph.signalAt(i)?.y||0),0)
                        }
                        Btn { x: 25; cy: 94; height: 38; icon: lane.level?"speaker":"muted"; tone: lane.tone; variant: 3; tip: lane.level?qsTr("Couper à la lecture"):qsTr("Réactiver le son"); onClicked: graph.mute(lane.index) }
                        SliderBar { x: 75; cy: 94; width: parent.width-194; high: 200; value: lane.level; tone: lane.tone; weight: 4; tip: qsTr("Volume de lecture par défaut"); onMoved: v=>prefs.mix(lane.index,v) }
                        Txt { x: parent.width-width-30; cy: 94; mono: true; weight: 600; px: 16; tone: lane.tone; text: lane.level+qsTr(" %") }
                    }
                    Socket { x: -9; y: parent.height/2-9; tone: ink.border; visible: !lane.inputs.length }
                }
            }
            Repeater {
                model: graph.sources.length
                delegate: Item {
                    id: node
                    required property int index
                    readonly property int target: graph.routes[index]??0
                    readonly property bool flying: graph.dragging===index
                    readonly property color pigment: graph.sources[index]?.enabled?ink.track(target):ink.muted
                    anchors.fill: parent; z: flying?7:4
                    WavePill {
                        objectName: "route"+node.index
                        x: graph.centre-75; y: graph.mid(node.index)-24; level: graph.signalAt(node.index)
                        live: graph.observing
                        active: !!graph.sources[node.index]?.enabled; tone: node.pigment
                        enabled: !graph.locked
                        onClicked: graph.openRoute(this,node.index)
                    }
                    Socket {
                        id: outSocket
                        objectName: "destination"+node.index
                        x: (node.flying?graph.dragX:graph.trackX)-9
                        y: (node.flying?graph.dragY:graph.endpoint(node.index,node.target))-9
                        tone: node.pigment
                        scale: node.flying?1.32:handle.hover?1.18:1
                        Behavior on y { enabled: !node.flying; NumberAnimation { duration: ink.ms(218); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
                        Behavior on scale { NumberAnimation { duration: ink.ms(145) } }
                        Hit {
                            id: handle
                            anchors.margins: -4
                            enabled: !graph.locked; preventStealing: true
                            property point origin
                            property bool moved: false
                            cursorShape: pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                            tip: ink.tip(qsTr("Déplacer la sortie"),"wave","",qsTr("Faites glisser ce point sur la piste de destination ou cliquez pour la choisir."))
                            onPressed: mouse=>{ origin=mapToItem(board,mouse.x,mouse.y); moved=false }
                            onPositionChanged: mouse=>{
                                if (!pressed || (moved && graph.dragging<0)) return
                                const p=mapToItem(board,mouse.x,mouse.y)
                                if (!moved && Math.abs(origin.x-p.x)+Math.abs(origin.y-p.y)<5) return
                                moved=true; graph.dragging=node.index; graph.drag(handle,mouse.x,mouse.y)
                            }
                            onReleased: if (moved) graph.release()
                            onCanceled: graph.cancel()
                            onClicked: mouse=>{ if (!mouse || !moved) graph.openRoute(handle,node.index) }
                        }
                    }
                }
            }
            Timer {
                interval: 16; running: graph.dragging>=0 && board.height>viewport.height; repeat: true
                onTriggered: {
                    const relative=graph.dragY-viewport.contentY
                    const dir=relative<37?-1:relative>viewport.height-37?1:0
                    if (!dir) return
                    const Y=Math.min(Math.max(0,viewport.contentY+dir*6),board.height-viewport.height)
                    graph.drag(board,graph.dragX,graph.dragY+Y-viewport.contentY)
                    viewport.contentY=Y
                }
            }
        }
    }
    ScrollThumb { view: viewport }
    Hairline { localScale: graph.parent?.scale || 1; x: 4; y: parent.height-173; width: parent.width-8 }
    Toggle { cx: 28; cy: parent.height-125; checked: !!graph.autoSource?.excludeSeparateApplications; enabled: !!graph.autoSource && !graph.locked
        tip: ink.tip(qsTr("Éviter de capter deux fois une application"),"wave","",graph.exceptions?qsTr("Les choix par application restent prioritaires."):qsTr("Ce réglage s’applique aux applications affectées à une autre piste.")); onFlipped: v=>prefs.exclusions(v) }
    Txt { x: 67; cy: parent.height-125; px: 16; weight: 600; text: qsTr("Exclure du jeu les applications affectées à une autre piste")+(graph.exceptions?"   ·   "+graph.exceptions+qsTr(" choix individuel")+(graph.exceptions>1?"s":""):"") }
    Btn { objectName: "addAudioSource"; x: parent.width-260; cy: parent.height-125; width: 260; icon: "plus"; text: qsTr("Ajouter une source"); available: !graph.locked; onClicked: graph.editSource(-1) }
    Btn { x: -12; cy: parent.height-35; text: qsTr("Le mixage des sources d’une même piste est définitif."); variant: 3; weight: 400
        tip: qsTr("Gérer les volumes habituels et les mixages par jeu"); onClicked: ui.openSheet("MixPanel") }
    Btn { x: parent.width-478; cy: parent.height-35; width: 214; text: qsTr("Actualiser"); icon: "refresh"; available: !prefs.discovering; onClicked: prefs.scan() }
    Btn { x: parent.width-251; cy: parent.height-35; width: 251; text: qsTr("Ajouter une piste"); icon: "plus"; variant: 1; available: !graph.locked; onClicked: graph.lane(-1) }
}
