import QtQuick

DialogFrame {
    id: dialog
    title: qsTr("Volumes habituels")
    subtitle: qsTr("Ces niveaux servent à la lecture et au montage. Les sources restent intactes.")
    panelWidth: 686; panelHeight: 544
    readonly property var mix: studio.options.mix
    readonly property var games: [""].concat(Object.keys(mix.games))
    Panel {
        x: 32; y: 140; width: parent.width-64; height: parent.height-241; fill: ink.bg
        ListView {
            id: list
            anchors.fill: parent; anchors.margins: 12; clip: true; model: dialog.games.length
            delegate: Item {
                id: row
                required property int index
                property string game: dialog.games[index]||""
                readonly property var dataRow: game?(dialog.mix.games[game]?.levels||{}):dialog.mix.levels
                width: list.width; height: 71
                Txt { x: 10; cy: 21; text: row.game||qsTr("Par défaut"); weight: 600; width: parent.width-160 }
                Txt { x: 10; cy: 47; text: Object.keys(row.dataRow).map(k=>k+" "+Math.round(row.dataRow[k]*100)+qsTr(" %")).join("  ·  ")||qsTr("Niveaux d’origine"); tone: ink.sub; width: parent.width-160 }
                Btn { x: parent.width-134; cy: 34; width: 125; variant: 3; text: qsTr("Rétablir"); icon: "undo"; onClicked: prefs.forgetMix(row.game) }
            }
        }
        ScrollThumb { view: list }
    }
    Btn { x: parent.width-200; cy: parent.height-50; width: 168; text: qsTr("Fermer"); variant: 1; onClicked: dialog.finish() }
}
