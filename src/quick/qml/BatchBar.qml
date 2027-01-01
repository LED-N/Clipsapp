import QtQuick

Item {
    id: batch
    property var shelf: clips
    // Hold the outgoing count and the three cached covers through the fade.
    property int count: 0
    property var covers: []
    property var totals: ({bytes:0,size:qsTr("0 o"),locked:0})
    function sync() {
        const paths=shelf.selection
        if (paths.length!==1) {
            count=paths.length
            covers=paths.slice(0,3)
        }
    }
    Component.onCompleted: { sync(); totals=shelf.selectedInfo }
    Connections {
        target: batch.shelf
        function onSelectionChanged() { batch.sync() }
        function onStatisticsChanged() { if (!batch.shelf.single) batch.totals=batch.shelf.selectedInfo }
    }
    readonly property bool locked: !!count && totals.locked===count
    readonly property bool starred: !!count && totals.stars===count
    property bool photos: false
    signal action(string name)
    height: 273
    Txt { x: 37; cy: 37; text: qsTr("Sélection multiple"); px: 17; weight: 600 }
    Txt { x: 37; cy: 72; text: batch.photos?qsTr("Ctrl + clic pour ajouter une capture, Maj + clic pour sélectionner une série."):qsTr("Ctrl + clic pour ajouter un clip, Maj + clic pour sélectionner une série."); tone: ink.sub }
    Btn { x: parent.width-310; cy: 51; width: 272; text: qsTr("Tout sélectionner"); icon: "selectall"; tip: ink.tip(text,icon,"Ctrl + A"); onClicked: batch.shelf.selectAll() }
    Panel {
        id: tray
        x: 34; y: 133; width: parent.width-72; height: 106
        radius: 21; border.color: ink.mix(ink.bg,ink.accent,.29)
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: ink.mix(ink.bg,ink.accent,.122) }
            GradientStop { position: .5; color: ink.mix(ink.bg,ink.text,.075) }
            GradientStop { position: 1; color: ink.mix(ink.bg,ink.text,.068) }
        }
        Repeater {
            model: batch.visible?batch.covers:[]
            Rectangle {
                required property int index
                required property string modelData
                x: 17+11*index; y: 26; width: 80; height: 54; radius: 10; color: ink.bg; z: 3-index
                Preview { anchors.fill: parent; anchors.margins: 2; radius: 9; media: batch.shelf.item(parent.modelData) }
            }
        }
        Glyph { cx: 64; cy: 53; d: 30; name: "selectall"; tone: ink.accent; visible: !batch.count }
        readonly property real squeeze: Math.max(0,Math.min(138,1188-width))
        Txt { x: 137; cy: 41; width: tray.width-940+tray.squeeze; text: batch.count?(batch.photos?(batch.count===1?qsTr("%1 capture sélectionnée"):qsTr("%1 captures sélectionnées")):(batch.count===1?qsTr("%1 clip sélectionné"):qsTr("%1 clips sélectionnés"))).arg(batch.count):qsTr("Sélection vide"); px: 18; weight: 600 }
        Txt { x: 137; cy: 68; width: tray.width-940+tray.squeeze; px: 14; tone: ink.sub
              text: (batch.photos?ink.bytes(batch.totals.bytes):batch.totals.size)+(batch.totals.locked?"  ·  "+batch.totals.locked+qsTr(" protégé(s)"):qsTr(" au total")) }
        FileHit {
            objectName: "dragBatch"
            shelf: batch.shelf
            anchors.rightMargin: 803-tray.squeeze
            enabled: batch.count>0
            keyboard: false
            cursorShape: pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
            tip: ink.tip(qsTr("Glisser la sélection"),"grip","",qsTr("Les fichiers originaux restent dans la bibliothèque."))
        }
        Row {
            visible: !!batch.count
            x: parent.width-792+tray.squeeze; y: 31; spacing: 12
            Btn { width: 134-tray.squeeze*.18; height: 44; text: qsTr("Classer"); icon: "tag"; tip: qsTr("Classer par jeu"); onClicked: batch.action("classify") }
            Btn {
                objectName: "batchFavorite"; width: 80-tray.squeeze*.13; height: 44
                icon: batch.starred?"starfill":"star"; variant: batch.starred?2:0; tone: batch.starred?ink.gold:ink.sub
                tip: ink.tip(batch.starred?qsTr("Retirer des favoris"):qsTr("Ajouter aux favoris"),"star","F")
                onClicked: batch.action("favorite")
            }
            Btn { width: 81-tray.squeeze*.13; height: 44; icon: batch.locked?"unlocked":"lock"
                tip: ink.tip(batch.locked?qsTr("Retirer la protection"):qsTr("Protéger la sélection"),"lock","",qsTr("La protection empêche le remplacement et la suppression."))
                onClicked: batch.action("protect") }
            Btn { width: 173-tray.squeeze*.26; height: 44; variant: 1; text: batch.photos?qsTr("Copier"):qsTr("Compresser"); icon: batch.photos?"copy":"compress"
                tip: batch.photos?ink.tip(qsTr("Copier"),"copy","Ctrl + C"):ink.tip(qsTr("Compresser la sélection"),"","","",[[qsTr("Sur ce PC"),qsTr("Réduire le poids des fichiers locaux.")],[qsTr("Pour le partage"),qsTr("Préparer une copie sous la limite choisie.")]])
                onClicked: batch.action(batch.photos?"copy":"compress") }
            Btn { width: 176-tray.squeeze*.3; height: 44; variant: 4; text: ui.deleteLabel; icon: "trash"; available: !batch.locked
                  tip: ui.deleteTip; onClicked: batch.action("trash") }
        }
        Hairline { x: parent.width-82; y: 35; height: 36; color: ink.border }
        Btn { x: parent.width-61; cy: 53; variant: 3; icon: "x"; tip: ink.tip(qsTr("Quitter la sélection"),"",qsTr("Échap")); onClicked: batch.action("clear") }
    }
}
