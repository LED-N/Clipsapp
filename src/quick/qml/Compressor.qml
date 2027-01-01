import QtQuick

Item {
    id: space
    objectName: "compressor"
    property int level: studio.options.compress.level||0
    property int engine: studio.options.compress.processor?1:0
    property int after: 0
    property bool progress: work.mode==="storage"
    readonly property real gain: [.20,.30,.38][level]+(engine?.07:0)
    readonly property real usable: width-70
    readonly property var levels: [qsTr("Fidèle"),qsTr("Équilibré"),qsTr("Élevé")]
    readonly property var tooltips: [qsTr("Priorité aux détails fins."),qsTr("Équilibre entre taille et détails."),qsTr("Gain maximal, avec une perte de détails possible.")]
    function back() { ui.go(0) }
    function start() {
        if (work.mode==="share" || work.mode==="local") { ui.openSheet("JobPanel"); return }
        const selected=packing.selection
        if (!selected.length) { studio.notice(qsTr("Sélectionnez des clips"),qsTr("Cliquez sur une ligne ou cochez l’ensemble de la liste."),"compress"); return }
        const repeated=selected.length===1 && !!clips.item(selected[0])?.details?.compressed
        let question=after===2?qsTr("L’original de chaque clip vérifié sera supprimé définitivement, sans passer par la corbeille. Cette action est irréversible."):
            after===1?qsTr("Après vérification de chaque fichier, son original sera envoyé à la corbeille."):""
        if (repeated) question+=(question?"\n\n":"")+qsTr("Cette vidéo est déjà compressée. La compresser à nouveau peut réduire sa qualité.")
        if (packing.protectedCount && after) question+=qsTr("\n\nLes clips protégés seront ignorés.")
        const run=()=>work.store(selected,space.level,space.engine===1,space.after,repeated)
        if (question) ui.confirm(qsTr("Compresser la sélection ?"),question,after===2?qsTr("Supprimer et remplacer"):after===1?qsTr("Remplacer"):qsTr("Recompresser"),run,after!==0)
        else run()
    }
    function stepBack() {
        if (progress && !work.running) { work.finish(); return true }
        return false
    }
    Item {
        anchors.fill: parent; visible: !space.progress
        Txt { x: 30; cy: 75; text: qsTr("Compresseur"); px: 34; weight: 700 }
        Segment {
            x: parent.width-443; width: 402; cy: 75; height: 43
            labels: [qsTr("Stockage local"),qsTr("Partager")]; current: 0
            onPicked: i=>{ if (i===1) ui.openShare(packing.selection) }
        }
        Panel {
            id: summary
            x: 29; y: 137; height: 155; width: space.usable+1
            readonly property real controls: width-Math.min(472,width*.342)
            readonly property real start: Math.min(width*.208,299)
            readonly property real length: Math.max(0,controls-start-Math.min(width*.08,118))
            Txt { x: 24; cy: 38; small: true; text: qsTr("Sélection") }
            Txt { x: 24; cy: 83; px: 29; weight: 700; text: packing.chosen+" clip"+(packing.chosen===1?"":"s") }
            Txt { x: 24; cy: 120; tone: ink.sub; text: ink.bytes(packing.total)+qsTr(" au total") }
            Txt { x: summary.start; cy: 38; small: true; text: qsTr("Espace occupé") }
            Txt { x: summary.start+summary.length-width; cy: 38; mono: true; tone: ink.sub; text: ink.bytes(packing.total) }
            Rectangle {
                x: summary.start; y: 65; width: summary.length; height: 20; color: ink.hover; radius: 4; clip: true
                Repeater {
                    model: Math.ceil(summary.length/6)
                    Rectangle { required property int index; width: 2; height: 15; rotation: 38; x: index*6; y: 2; color: ink.border }
                }
                Rectangle { anchors.fill: parent; visible: !packing.total; color: ink.line }
                Rectangle {
                    id: filled; height: 20; radius: 4; color: ink.accent
                    width: packing.chosen?parent.width*(1-space.gain):0
                    Behavior on width { NumberAnimation { duration: ink.ms(330); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
                }
                Hit { keyboard: false; cursorShape: Qt.ArrowCursor; tip: ink.tip(qsTr("Estimation indicative"),"info","",qsTr("La réduction dépend du contenu et du format d’origine. Un gain inférieur à 5 % laisse le fichier intact.")) }
            }
            Txt { x: summary.start; cy: 116; weight: 600; width: summary.length*.56; text: ink.bytes(packing.total*(1-space.gain))+(summary.length>495?qsTr(" estimés après compression"):qsTr(" estimés")) }
            Txt { x: summary.start+summary.length-width; cy: 116; weight: 600; tone: ink.accent; text: ink.bytes(packing.total*space.gain)+(summary.length>490?qsTr(" de réduction estimée"):qsTr(" de réduction")) }
            Hairline { x: summary.controls-59; y: 26; height: parent.height-52 }
            Item {
                x: summary.controls; width: parent.width-x-32; height: parent.height
                Btn {
                    x: 0; cy: 50; width: parent.width*.433; text: qsTr("Niveau %1").arg(i18n.english?space.levels[space.level]:space.levels[space.level].toLowerCase()); icon: "tune"; tip: space.tooltips[space.level]
                    onClicked: ui.menu(this,space.levels.map((t,i)=>({text:t,checked:space.level===i,tip:space.tooltips[i]})),i=>space.level=i,236,null,qsTr("Niveau de compression"))
                }
                Choice {
                    x: parent.width*.47; cy: 50; width: parent.width-x
                    options: [qsTr("GPU · Automatique"),"CPU · AV1"]; current: space.engine
                    tip: space.engine?qsTr("AV1 sur le processeur, plus lent."):qsTr("HEVC sur la carte graphique, avec repli logiciel.")
                    onPicked: i=>space.engine=i
                }
                Btn { objectName: "compressSelection"; cy: 108; width: parent.width; height: 41; variant: packing.chosen?1:0; icon: "minimize"; text: qsTr("Compresser la sélection"); onClicked: space.start() }
            }
        }
        Item {
            id: table
            x: 29; y: 319; width: space.usable+1; height: parent.height-y-106
            readonly property var columns: [72,width*.364,width*.536,width*.761]
            CheckBoxMark { cx: 30; cy: 23; checked: !!packing.count && packing.chosen===packing.count; mixed: !!packing.chosen && packing.chosen!==packing.count
                Hit { anchors.margins: -9; tip: qsTr("Tout sélectionner"); onClicked: packing.all(packing.chosen!==packing.count) }
            }
            Repeater {
                model: [qsTr("Fichier"),qsTr("Durée"),qsTr("Taille"),qsTr("Gain estimé")]
                Item {
                    required property int index
                    required property string modelData
                    x: table.columns[index]; height: 45; width: 152
                    Txt { small: true; text: parent.modelData; cy: 23; tone: heading.hover?ink.accent:ink.muted }
                    Hit { id: heading; tip: qsTr("Trier"); onClicked: packing.sort(Math.min(2,parent.index)) }
                }
            }
            ListView {
                id: rows
                objectName: "compression-list"
                y: 46; width: table.width; height: table.height-y+1; clip: true; reuseItems: true; boundsBehavior: Flickable.StopAtBounds
                model: packing
                delegate: Item {
                    id: cell
                    required property int index
                    required property var clip
                    required property bool checked
                    readonly property var dataRow: clip?clip.details:({})
                    width: rows.width; height: 65
                    Rectangle {
                        x: 9; y: 1; width: parent.width-18; height: parent.height-2; radius: 11
                        color: cell.checked?ink.mix(ink.bg,ink.accent,hit.hover?.11:.065):hit.hover?ink.mix(ink.bg,ink.text,.038):"transparent"
                        Behavior on color { ColorAnimation { duration: ink.ms(108) } }
                    }
                    CheckBoxMark { cx: 30; cy: 32.5; checked: cell.checked }
                    Preview { x: 72; y: 9.5; width: 81; height: 46; radius: 7; media: cell.clip }
                    Txt { x: 170; cy: 22.5; text: cell.dataRow.name||""; width: table.columns[1]-x-16; px: 16; weight: 600 }
                    Txt { x: 170; cy: 43.5; text: cell.dataRow.game||""; width: table.columns[1]-x-16; px: 13; tone: ink.sub }
                    Txt { x: table.columns[1]; cy: 32.5; mono: true; text: cell.dataRow.clock||"—"; tone: ink.sub }
                    Txt { x: table.columns[2]; cy: 32.5; mono: true; text: cell.dataRow.size||"—"; weight: 600 }
                    Rectangle {
                        x: table.columns[2]+95; y: 29.5; width: Math.min(171,table.columns[3]-x-35); height: 6; radius: 4; color: ink.line
                        Rectangle { width: parent.width*(cell.dataRow.bytes||0)/Math.max(1,packing.largest); height: 6; radius: 3; color: cell.checked?ink.accent:ink.quiet }
                    }
                    Txt { x: table.columns[3]; cy: 32.5; mono: true; text: cell.dataRow.compressed?qsTr("Déjà compressé"):"−"+ink.bytes((cell.dataRow.bytes||0)*space.gain); weight: 600; tone: cell.checked?ink.accent:ink.sub }
                    Glyph { cx: parent.width-50; cy: 32.5; visible: !!cell.dataRow.locked; name: "lock"; d: 17; tone: ink.accent }
                    Hairline { x: 22; y: 64; width: parent.width-44 }
                    Hit { id: hit; tip: cell.dataRow.locked?qsTr("Original protégé"):""; onClicked: packing.toggle(cell.index) }
                }
            }
            ScrollThumb { view: rows }
            Txt { visible: !packing.count; anchors.centerIn: parent; text: qsTr("Aucun clip à compresser dans cette bibliothèque."); px: 18; tone: ink.sub }
        }
        Item {
            x: 29; width: space.usable; y: parent.height-97; height: 44
            Glyph { cx: 13; cy: 22; name: "foldercheck"; d: 18; tone: ink.sub }
            Txt { x: 33; cy: 22; text: qsTr("Après compression"); weight: 600; tone: ink.sub }
            Choice {
                x: 194; cy: 22; width: 267; current: space.after; menuWidth: 315
                options: [qsTr("Garder les originaux"),qsTr("Remplacer · Corbeille"),{text:qsTr("Remplacer · Suppression définitive"),danger:true}]
                onPicked: i=>space.after=i
            }
            Txt { x: 480; cy: 22; visible: packing.protectedCount>0; tone: ink.muted; text: qsTr("Les clips protégés restent intacts."); px: 14 }
            Btn { x: parent.width-270; cy: 22; width: 267; text: qsTr("Retour à la bibliothèque"); icon: "back"; variant: 3; onClicked: space.back() }
            Btn { x: parent.width-560; cy: 22; visible: work.oldCopies.length>0; icon: "trash"; text: qsTr("Anciennes copies (")+work.oldCopies.length+")"; variant: 3
                onClicked: ui.confirm(qsTr("Nettoyer les anciennes copies ?"),(work.oldCopies.length===1?qsTr("Mettre à la corbeille l’ancienne copie du dossier Partage Discord. L’original est conservé."):qsTr("Mettre à la corbeille les %1 anciennes copies du dossier Partage Discord. Les originaux sont conservés.").arg(work.oldCopies.length)),qsTr("Corbeille"),()=>work.cleanCopies(),true) }
        }
    }
    Loader { anchors.fill: parent; active: space.progress; source: "CompressionResult.qml" }
    Shortcut { sequence: "Ctrl+A"; enabled: !space.progress && !ui.modal && !ui.typing; onActivated: packing.all(true) }
}
