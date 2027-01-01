import QtQuick
import Clipsapp 1.0

Item {
    id: capturePage
    readonly property var profile: studio.profile
    readonly property var image: profile.video
    readonly property string sourceName: (prefs.devices.video||[]).find(t=>t.id===image.targetId)?.text || image.targetLabel
    readonly property var buffer: profile.replay
    readonly property var info: prefs.captureInfo
    readonly property bool memory: buffer.storage==="memory"
    readonly property var startup: studio.options.startup
    readonly property var encoders: ["auto","nvenc","amf","mf"]
    readonly property real extra: (width-1147)/3
    function sourceList() {
        if (!locked) ui.openSheet("CapturePicker")
    }
    function editSeconds() {
        ui.openSheet("NumberPanel",{title:qsTr("Durée du replay"),low:15,high:600,units:qsTr("secondes"),number:buffer.durationSeconds,callback:n=>prefs.set("duration",n)})
    }
    readonly property bool locked: !!studio.capture.busy
    Group {
        id: source
        width: 383+capturePage.extra; height: parent.height
        title: "Source"; icon: "monitor"
        Btn { x: parent.width-64; cy: 39; height: 34; icon: "refresh"; variant: 3; tip: qsTr("Actualiser les sources"); available: !capturePage.locked && !prefs.discovering; onClicked: prefs.scan() }
        Rectangle {
            x: 23; y: 103; width: parent.width-46; height: 172
            radius: 9; color: ink.bg
            Glyph { visible: !selectedWindow.ready; cx: parent.width/2; cy: 72; name: "monitor"; d: 32; tone: ink.quiet }
            Txt { visible: !selectedWindow.ready; cy: 113; x: 8; width: parent.width-16; horizontalAlignment: Text.AlignHCenter; tone: ink.muted
                text: prefs.discovering?qsTr("Actualisation…"):!capturePage.image.targetId?qsTr("Choisir une source"):
                      !studio.active?qsTr("Aperçu en pause"):qsTr("Aperçu indisponible") }
            CaptureThumbnail {
                id: selectedWindow
                anchors.fill: parent; anchors.margins: 3
                target: prefs.livePreviews && studio.active && !ui.modal && !ui.menuOpen && ui.page===6 && ui.detail===0 &&
                        capturePage.image.targetId.startsWith("window:") ? capturePage.image.targetId:""
            }
            RoundedImage { anchors.fill: parent; radius: 9; source: prefs.screenImage; cache: false }
            Rectangle {
                x: 13; y: 16; radius: 13; color: "#cc0a0a11"; height: 26; width: screenName.width+22; visible: !!prefs.screenImage
                Txt { id: screenName; cy: 13; x: 11; width: Math.min(implicitWidth,source.width-103); px: 13; weight: 600; tone: "white"
                    text: capturePage.sourceName.split(" · ")[0]||qsTr("Source vidéo") }
            }
            Hit { enabled: !capturePage.locked; tip: ink.tip(qsTr("Aperçu de la source"),"monitor","",qsTr("Choisissez un écran ou une fenêtre. L’aperçu est suspendu en arrière-plan.")); onClicked: capturePage.sourceList() }
        }
        Btn {
            id: chooseScreen; objectName: "chooseCapture"; available: !capturePage.locked
            x: 23; cy: 319; width: parent.width-46; caret: true; alignLeft: true
            text: capturePage.sourceName || (prefs.discovering?qsTr("Détection…"):qsTr("Sélectionner un écran"))
            tip: text; onClicked: capturePage.sourceList()
        }
        SetRow { enabled: !capturePage.locked; cy: 391; label: qsTr("Détecter le jeu"); check: capturePage.profile.detectGame; tip: ink.tip(label,"pad","",qsTr("Classe les clips selon le jeu actif.")); onFlipped: v=>prefs.set("detectGame",v) }
        Entry { enabled: !capturePage.locked; x: 23; cy: 435; width: parent.width-46; visible: !capturePage.profile.detectGame; placeholder: qsTr("Nom du jeu ou de la catégorie"); lengthLimit: 80
            text: capturePage.profile.gameName; onEdited: v=>prefs.set("gameName",v) }
        SetRow { enabled: !capturePage.locked; cy: capturePage.profile.detectGame?451:481; label: qsTr("Inclure le curseur Windows"); tip: ink.tip(label,"","",qsTr("Le pointeur dessiné dans l’image du jeu reste visible.")); check: capturePage.image.captureCursor; onFlipped: v=>prefs.set("cursor",v) }
        Txt { x: 23; y: capturePage.profile.detectGame?483:503; width: parent.width-46; px: 14; tone: ink.muted; wrapMode: Text.Wrap
            text: qsTr("Les pointeurs du jeu intégrés à l’image restent visibles même quand cette option est désactivée.") }
        SetRow { cy: parent.height-129; label: qsTr("Dossier"); value: capturePage.info.folder; tip: value }
        Btn { x: 23; cy: parent.height-52; width: parent.width-46; text: qsTr("Modifier le dossier"); icon: "folder"; onClicked: prefs.chooseFolder() }
    }
    Group {
        id: quality; enabled: !capturePage.locked
        x: source.width+16; width: 369+capturePage.extra; height: parent.height
        title: qsTr("Image"); icon: "video"
        Txt { x: 23; cy: 117; small: true; text: qsTr("Résolution") }
        Segment { x: 23; cy: 165; width: parent.width-46; labels: ["1080p","1440p","2160p"]; current: [1080,1440,2160].indexOf(capturePage.image.height)
            tips: [qsTr("1 920 × 1 080"),qsTr("2 560 × 1 440"),qsTr("3 840 × 2 160")]; onPicked: i=>prefs.set("resolution",[1080,1440,2160][i]) }
        Txt { x: 23; cy: 228; small: true; text: qsTr("Fréquence   /   i/s") }
        Segment { x: 23; cy: 276; width: parent.width-46; labels: ["30","60","120","144"]; current: [30,60,120,144].indexOf(capturePage.image.fps)
            onPicked: i=>prefs.set("fps",[30,60,120,144][i]) }
        Txt { x: 23; cy: 338; small: true; text: qsTr("Qualité")+(capturePage.image.preset?"":qsTr("   /   Sur mesure")) }
        Segment { x: 23; cy: 386; width: parent.width-46; labels: [qsTr("Léger"),qsTr("Équilibré"),qsTr("Haut")]; current: ["light","balanced","high"].indexOf(capturePage.image.preset)
            onPicked: i=>prefs.set("preset",["light","balanced","high"][i]) }
        SetRow { cy: 466; label: qsTr("Encodeur") }
        Choice {
            x: parent.width-206; cy: 466; width: 183; menuWidth: 249
            options: ["Auto","NVENC","AMD AMF","Windows"].map(s=>s+(capturePage.image.codec==="hevc"?" HEVC":" H.264"))
            current: capturePage.encoders.indexOf(capturePage.image.encoder)
            empty: capturePage.image.encoder.toUpperCase()
            onPicked: i=>prefs.set("encoder",capturePage.encoders[i])
        }
        SetRow { cy: 531; label: capturePage.image.rateControl==="quality"?qsTr("Débit maximal"):qsTr("Débit"); value: capturePage.image.bitrateMbps+" Mbit/s" }
        Btn { x: 23; cy: parent.height-52; width: parent.width-46; text: qsTr("Effort et options avancées"); icon: "settings"; onClicked: ui.openSheet("VideoPanel") }
    }
    Group {
        id: replay
        x: quality.x+quality.width+16; width: parent.width-x; height: parent.height
        title: "Replay"; icon: "history"
        Item {
            x: 24; y: 110; width: parent.width-48; height: 82
            Txt { id: seconds; cy: 41; px: 55; weight: 700; tone: durationArea.hover?ink.text:ink.accent; text: capturePage.buffer.durationSeconds }
            Txt { x: seconds.width+17; cy: 55; px: 21; weight: 600; tone: ink.sub; text: qsTr("secondes") }
            Hit { id: durationArea; enabled: !capturePage.locked; tip: ink.tip(qsTr("Durée du replay"),"history","",qsTr("Saisir une durée entre 15 et 600 secondes.")); onClicked: capturePage.editSeconds() }
        }
        // Give the first two minutes more travel without limiting longer replays.
        SliderBar { enabled: !capturePage.locked; x: 20; cy: 217; width: parent.width-40; high: 100; stride: .1; weight: 4
            value: 100*Math.log(capturePage.buffer.durationSeconds/15)/Math.log(40)
            onMoved: n=>prefs.set("duration",Math.round(3*Math.pow(40,n/100))*5) }
        Txt { x: 23; cy: 272; small: true; text: qsTr("Stockage du tampon") }
        Segment { enabled: !capturePage.locked; x: 23; cy: 316; width: parent.width-46; labels: [qsTr("Mémoire"),qsTr("Disque")]; current: capturePage.memory?0:1
            tips: [qsTr("Conserver le tampon en mémoire vive"),qsTr("Écrire les fragments temporaires sur le disque")]
            onPicked: i=>prefs.set("storage",i?"disk":"memory") }
        SetRow { cy: 387; label: qsTr("Plafond") }
        Choice {
            available: !capturePage.locked; x: parent.width-174; cy: 387; width: 151
            property var levels: capturePage.memory?[128,256,512,1024,2048,4096,6144,8192]:[1024,2048,4096,8192,16384,32768,65536,131072,262144]
            options: levels.map(n=>capturePage.memory?n.toLocaleString(Qt.locale(i18n.english?"en_US":"fr_FR"),"f",0)+qsTr(" Mio"):n/1024+qsTr(" Gio")).concat([qsTr("Personnaliser…")])
            current: levels.indexOf(capturePage.info.limit); empty: capturePage.info.limit+qsTr(" Mio")
            onPicked: i=>{
                const key=capturePage.memory?"memory":"diskLimit"
                if (i<levels.length) prefs.set(key,levels[i])
                else ui.openSheet("NumberPanel",{title:qsTr("Plafond du tampon"),low:levels[0],high:levels[levels.length-1],units:qsTr("Mio"),number:capturePage.info.limit,callback:n=>prefs.set(key,n)})
            }
        }
        SetRow { cy: 449; label: qsTr("Lancement") }
        Choice {
            x: parent.width-174; cy: 449; width: 151; menuWidth: 228
            options: [qsTr("Manuel"),qsTr("Au démarrage"),qsTr("Selon les jeux")]
            current: ["off","launch","games"].indexOf(capturePage.startup.autoReplay)
            onPicked: i=>{
                if (i===2) ui.openSheet("GamesPanel")
                else prefs.set("autoReplay",i?"launch":"off")
            }
        }
        Hairline { localScale: capturePage.parent?.scale || 1; x: 23; y: 502; width: parent.width-46 }
        Txt { x: 23; cy: 542; px: 19; weight: 600; text: "≈ "+capturePage.info.minute+qsTr(" Mo par minute") }
        Txt {
            x: 23; y: 568; width: parent.width-46; px: 14; wrapMode: Text.Wrap
            readonly property int n: capturePage.info.lanes
            tone: capturePage.info.over?ink.gold:ink.sub
            text: capturePage.info.over?qsTr("Le plafond limite le replay à environ ")+Math.floor(capturePage.buffer.durationSeconds*capturePage.info.limit/Math.max(1,capturePage.info.usage))+qsTr(" s.")
                 :n?qsTr("Estimation avec ")+n+(n>1?qsTr(" pistes audio."):qsTr(" piste audio.")):qsTr("Estimation sans piste audio.")
        }
        Btn { x: 23; cy: parent.height-52; width: parent.width-46; text: qsTr("Raccourcis"); icon: "keyboard"; variant: 2; onClicked: ui.go(6,2) }
    }
}
