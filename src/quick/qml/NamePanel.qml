import QtQuick

DialogFrame {
    id: dialog
    property string label
    property string value
    property string acceptText: qsTr("Valider")
    property int limit: 70
    property var callback
    panelHeight: subtitle?291:254
    function apply() {
        const value=entry.text.trim()
        if (value && callback(value)!==false) finish()
    }
    Txt { x: 32; cy: parent.height-165; small: true; text: dialog.label }
    Entry { id: entry; x: 32; cy: parent.height-121; width: parent.width-64; text: dialog.value; lengthLimit: dialog.limit; onAccepted: dialog.apply() }
    Btn { x: parent.width-339; cy: parent.height-48; width: 143; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn { x: parent.width-184; cy: parent.height-48; width: 152; text: dialog.acceptText; variant: 1; available: !!entry.text.trim(); onClicked: dialog.apply() }
    Component.onCompleted: entry.edit()
}
