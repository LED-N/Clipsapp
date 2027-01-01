import QtQuick

Item {
    id: screen
    objectName: "discord"
    readonly property var paths: ui.sharePaths
    readonly property bool single: paths.length===1
    readonly property var selected: single?clips.item(paths[0]):null
    readonly property bool ready: !single || (selected && deck.path===selected.path && deck.ready)
    readonly property var info: selected?selected.details:({})
    readonly property var codecs: ["h264","hevc","av1"]
    readonly property var sizes: [10,20,50,100,500,1000]
    property real limit: studio.options.discord.limitBytes/1000000
    property int codec: codecs.indexOf(studio.options.discord.codec)
    property bool resize: studio.options.discord.autoResize
    readonly property var calc: {
        const observed=deck.editing
        return single && ready?work.estimate(Math.round(limit*1000000),codecs[codec],resize):({})
    }
    readonly property real bytes: work.inputSize(screen.paths)
    readonly property bool possible: !!ready && !!paths.length && (!single || !!calc.feasible)
    readonly property real leftWidth: Math.min(544,(width-70)*.354)
    readonly property real room: Math.max(611,height-201)
    function back() { ui.go(ui.shareFrom,ui.shareDetail) }
    function run() {
        if (work.mode==="share" || work.mode==="local") { ui.openSheet("JobPanel"); return }
        if (work.share(paths,Math.round(limit*1000000),codecs[codec],resize,single)) ui.openSheet("JobPanel")
    }
    function edit() {
        if (!selected) return
        clips.resetFilters()
        clips.select(selected.path)
        ui.go(3)
    }
    function enlarge() {
        if (!single || !selected) return
        if (clips.single!==selected) { clips.resetFilters(); clips.select(selected.path) }
        ui.viewMedia(false)
    }
    Btn { x: 30; cy: 75; icon: "chevleft"; tip: qsTr("Retour"); onClicked: screen.back() }
    Txt { x: 91; cy: 75; text: qsTr("Copie pour Discord"); px: 34; weight: 700 }
    Badge { x: parent.width-274; cy: 73; text: qsTr("Fichier local temporaire") }
    Panel {
        id: choices
        x: 30; y: 130; width: screen.leftWidth; height: screen.room
        readonly property real f: height/727
        Txt { x: 25; cy: 46*choices.f; text: qsTr("Paramètres de la copie"); px: 23; weight: 700 }
        Txt { x: 25; cy: 125*choices.f; small: true; text: qsTr("Limite choisie") }
        Btn {
            id: limits
            x: 25; cy: 173*choices.f; width: parent.width-50; height: 42; text: String(screen.limit).replace(".",i18n.english?".":",")+qsTr(" Mo"); alignLeft: true; caret: true
            onClicked: {
                const values=screen.sizes.map(n=>({text:n+qsTr(" Mo"),checked:n===screen.limit}))
                values.push({text:qsTr("Personnalisée…"),icon:"edit"})
                ui.menu(limits,values,i=>{
                    if (i<screen.sizes.length) screen.limit=screen.sizes[i]
                    else ui.openSheet("NumberPanel",{title:qsTr("Limite par fichier"),units:qsTr("Mo"),number:Math.round(screen.limit),low:1,high:10000,callback:n=>screen.limit=n})
                },width)
            }
        }
        Txt { x: 25; cy: 243*choices.f; small: true; text: qsTr("Codec vidéo") }
        Segment {
            x: 25; cy: 289*choices.f; width: parent.width-50; height: 42; labels: ["H.264","HEVC","AV1"]; current: screen.codec
            tips: [qsTr("Large compatibilité"),qsTr("Fichier compact, lecteur compatible requis"),qsTr("Fichier compact, encodage sur le processeur")]
            onPicked: i=>screen.codec=i
        }
        Txt { x: 25; cy: 365*choices.f; text: qsTr("Réduire la résolution si nécessaire"); px: 15; weight: 600 }
        Toggle { cx: parent.width-48; cy: 365*choices.f; checked: screen.resize; onFlipped: b=>screen.resize=b }
        Hairline { x: 25; y: 417*choices.f; width: parent.width-50 }
        Txt { x: 26; cy: 460*choices.f; text: ink.bytes(screen.single && deck.duration?screen.bytes*deck.length/deck.duration:screen.bytes); mono: true; px: 16; tone: ink.sub }
        Glyph { cx: 144; cy: 460*choices.f; name: "arrright"; d: 18; tone: ink.sub }
        Txt {
            x: 184; cy: 460*choices.f; px: 30; weight: 700; width: parent.width-x-28; tone: screen.possible?ink.accent:ink.gold
            text: !screen.single?"≤ "+screen.limit+qsTr(" Mo / clip"):!screen.ready?"…":screen.possible?(screen.calc.copy?"≈ "+ink.bytes(screen.calc.bytes):"≤ "+screen.limit+qsTr(" Mo")):qsTr("Limite trop basse")
        }
        Txt {
            x: 25; cy: 521*choices.f; width: parent.width-50; tone: ink.sub; wrapMode: Text.Wrap
            text: screen.calc.height && screen.calc.height<deck.editing.height?qsTr("Résolution estimée   ·   ")+screen.calc.width+" × "+screen.calc.height+" px":qsTr("L’original et le montage restent dans la bibliothèque.")
        }
        Txt { x: 25; cy: 592*choices.f; width: parent.width-50; tone: ink.sub; lineHeight: 1.32
              text: screen.single?qsTr("Glissez la copie dans Discord avant de fermer\ncette fenêtre. Aucun envoi automatique."):qsTr("Chaque fichier respecte sa propre limite.\nAucun envoi automatique.") }
        Btn {
            x: 25; cy: 670*choices.f; width: parent.width-50; height: 55; icon: "export"; variant: 1
            text: screen.single?qsTr("Préparer la copie"):qsTr("Préparer les %1 copies").arg(screen.paths.length); available: screen.possible && !work.running
            onClicked: screen.run()
        }
    }
    Loader {
        x: choices.x+choices.width+30; y: choices.y; width: screen.width-x-40; height: choices.height
        sourceComponent: screen.single?one:many
    }
    Component {
        id: one
        Item {
            FilmSurface {
                id: picture
                width: parent.width; height: Math.min(parent.height-212,width*9/16); radius: 16; media: screen.selected
                Component.onCompleted: deck.fit(Math.round(width*ui.scale*Screen.devicePixelRatio),Math.round(height*ui.scale*Screen.devicePixelRatio))
                Hit { enabled: !ui.modal; onClicked: deck.toggle(true); onDoubleClicked: screen.enlarge(); tip: ink.tip(qsTr("Lire l’extrait"),"play",qsTr("Espace")) }
                Badge { x: 17; cy: 30; text: screen.ready?deck.editing.height+"p    ·    "+deck.info.fps+qsTr(" i/s"):qsTr("Extrait"); color: "#b1070a10"; tone: "white" }
                Btn { x: parent.width-98; cy: 32; icon: "camera"; tone: "white"; base: "#bb0b111b"; variant: 3; tip: qsTr("Capturer cette image"); onClicked: studio.still() }
                Btn { x: parent.width-51; cy: 32; icon: "expand"; tone: "white"; base: "#bb0b111b"; variant: 3; tip: qsTr("Plein écran"); onClicked: screen.enlarge() }
                Rectangle { width: parent.width; height: 113; y: parent.height-height; bottomLeftRadius: 16; bottomRightRadius: 16
                    gradient: Gradient { GradientStop { position: 0; color: "#0005070a" } GradientStop { position: 1; color: "#ea05070a" } }
                }
                Btn { x: 19; cy: height+picture.height-77; width: 40; height: 40; radius: 20; base: "white"; variant: 3; tone: "#101016"; icon: deck.playing?"pause":"play"; onClicked: deck.toggle(true) }
                Txt { x: 77; cy: picture.height-37; mono: true; weight: 650; tone: "white"; text: ink.clock(deck.position,false)+" / "+ink.clock(deck.duration,false) }
                Btn { x: picture.width-169; cy: picture.height-37; icon: deck.volume?"speaker":"muted"; tone: "white"; variant: 3; property int previous: 76
                    onClicked: if (deck.volume) { previous=deck.volume; deck.volume=0 } else deck.volume=previous }
                SliderBar { x: picture.width-125; cy: picture.height-37; width: 100; tone: "white"; value: deck.volume; onMoved: n=>deck.volume=n }
            }
            Txt { cy: picture.height+48; width: parent.width-215; px: 24; weight: 700; text: screen.info.name||qsTr("Clip indisponible") }
            Txt { cy: picture.height+87; tone: ink.sub; text: qsTr("Extrait de %1").arg(ink.duration(deck.length))+"    ·    "+deck.editing.height+"p    ·    "+deck.info.fps+qsTr(" i/s") }
            Btn { x: parent.width-185; cy: picture.height+51; width: 185; height: 42; text: qsTr("Modifier"); icon: "edit"; available: !!screen.selected; onClicked: screen.edit() }
            RangeBar {
                x: 8; y: picture.height+114; width: parent.width-16; showTimes: true
                Txt { visible: deck.begin>deck.duration*.08; cy: 65; mono: true; tone: ink.sub; text: "00:00"; px: 13 }
                Txt { visible: deck.end<deck.duration*.92; x: parent.width-width; cy: 65; mono: true; tone: ink.sub; text: ink.clock(deck.duration,false); px: 13 }
            }
        }
    }
    Component {
        id: many
        Panel {
            Txt { x: 24; cy: 46; text: qsTr("Fichiers à partager"); px: 23; weight: 700 }
            Badge { x: parent.width-width-26; cy: 46; text: screen.paths.length+" clips" }
            ListView {
                id: multiple
                x: 24; y: 89; width: parent.width-48; height: parent.height-y-24; clip: true; model: screen.paths; boundsBehavior: Flickable.StopAtBounds
                delegate: Item {
                    required property string modelData
                    readonly property var item: clips.item(modelData)
                    width: multiple.width; height: 90
                    Preview { x: 0; y: 15; width: 107; height: 60; radius: 10; media: parent.item }
                    Txt { x: 129; cy: 31; width: parent.width-315; text: parent.item?.details.name||qsTr("Indisponible"); weight: 600; px: 17 }
                    Txt { x: 129; cy: 59; tone: ink.sub; text: parent.item?.details.game||"" }
                    Txt { x: parent.width-149; cy: 45; mono: true; text: parent.item?.details.size||"—" }
                    Btn { x: parent.width-50; cy: 45; icon: "x"; variant: 3; tip: qsTr("Retirer de la sélection")
                        onClicked: {
                            const path=parent.modelData
                            const rest=screen.paths.filter(file=>file!==path)
                            ui.sharePaths=rest
                            if (rest.length===1) deck.select(clips.item(rest[0]))
                        }
                    }
                    Hairline { y: 89; width: parent.width }
                }
            }
            ScrollThumb { view: multiple }
        }
    }
    Shortcut { sequence: "Space"; autoRepeat: false; enabled: screen.single && !ui.fullscreen && !ui.modal && !ui.typing; onActivated: deck.toggle(true) }
}
