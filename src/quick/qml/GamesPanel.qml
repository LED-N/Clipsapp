import QtQuick

DialogFrame {
    id: dialog
    property var games: studio.options.startup.games
    panelWidth: 741; panelHeight: 590
    title: qsTr("Replay automatique")
    subtitle: qsTr("Démarrer à l’ouverture d’un de ces jeux et arrêter 30 s après sa fermeture.")
    Panel {
        x: 32; y: 143; width: parent.width-64; height: parent.height-255; fill: ink.bg
        Txt { anchors.centerIn: parent; tone: ink.muted; text: qsTr("Choisissez le programme du premier jeu."); visible: !dialog.games.length }
        ListView {
            id: list; anchors.fill: parent; anchors.margins: 9; clip: true; boundsBehavior: Flickable.StopAtBounds
            model: dialog.games.length
            delegate: Item {
                id: row
                required property int index
                readonly property string path: dialog.games[index]||""
                width: list.width; height: 65
                Glyph { name: "pad"; d: 23; cx: 28; cy: 31; tone: ink.accent }
                Txt { text: row.path.split("/").pop(); x: 53; cy: 21; weight: 600; width: parent.width-117 }
                Txt { text: row.path; x: 53; cy: 43; px: 13; tone: ink.muted; width: parent.width-117; elide: Text.ElideMiddle }
                Btn { x: parent.width-51; cy: 31; icon: "x"; variant: 3; tip: qsTr("Retirer de la liste"); onClicked: prefs.removeGame(row.index) }
            }
        }
        ScrollThumb { view: list }
    }
    Btn { x: 32; cy: parent.height-55; width: 187; text: qsTr("Ajouter un jeu"); icon: "plus"; onClicked: prefs.addGame() }
    Btn { x: parent.width-297; cy: parent.height-55; width: 265; text: qsTr("Activer pour ces jeux"); icon: "check"; variant: 1; available: dialog.games.length>0; onClicked: {prefs.set("autoReplay","games"); dialog.finish()} }
}
