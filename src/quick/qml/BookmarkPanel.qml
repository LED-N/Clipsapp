import QtQuick

DialogFrame {
    id: dialog
    property int at
    property string clock
    property string initial
    property bool exists
    panelWidth: 548; panelHeight: 283
    title: qsTr("Nom du signet")
    subtitle: qsTr("Le nom permet de retrouver ce clip dans la bibliothèque.")
    function add() {
        if (exists) deck.label(at,entry.text)
        else deck.mark(at,entry.text)
        finish()
    }
    Txt { x: parent.width-75-width; cy: 48; text: dialog.clock; px: 17; weight: 600; mono: true; tone: ink.accent }
    Entry { id: entry; objectName: "markText"; x: 32; cy: 156; width: parent.width-64; text: dialog.initial; placeholder: qsTr("Description facultative"); icon: "flag"; lengthLimit: 100; onAccepted: dialog.add() }
    Btn { x: 168; cy: 232; width: 150; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn { x: 331; cy: 232; width: 177; text: qsTr("Enregistrer"); icon: "check"; variant: 1; onClicked: dialog.add() }
    Component.onCompleted: entry.edit()
}
