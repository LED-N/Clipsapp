import QtQuick

DialogFrame {
    id: dialog
    property int low: 0
    property int high: 100
    property string units: ""
    property int number: 0
    property var callback
    panelHeight: 237; panelWidth: 479
    function apply() {
        if (!entry.input.acceptableInput) return
        const n=Number(entry.text), fn=callback
        finish()
        fn(n)
    }
    Entry {
        id: entry
        x: 32; cy: 119; width: 135; text: dialog.number
        validator: IntValidator { bottom: dialog.low; top: dialog.high }
        invalid: !input.acceptableInput; onAccepted: dialog.apply()
    }
    Txt { x: 188; cy: 119; tone: ink.sub; text: dialog.low+" – "+dialog.high+" "+dialog.units }
    Btn { x: parent.width-339; cy: parent.height-48; width: 143; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn { x: parent.width-184; cy: parent.height-48; width: 152; text: qsTr("Valider"); variant: 1; available: entry.input.acceptableInput; onClicked: dialog.apply() }
    Component.onCompleted: entry.edit()
}
