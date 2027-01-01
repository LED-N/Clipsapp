import QtQuick

DialogFrame {
    id: dialog
    property string label
    property bool destructive: false
    property var callback
    property var cancel
    panelHeight: Math.max(232,body.implicitHeight+183)
    property string description
    onRejected: if (cancel) cancel()
    Txt { id: body; x: 31; y: 82; width: parent.width-62; text: dialog.description; wrapMode: Text.Wrap; elide: Text.ElideNone; tone: ink.sub; px: 16 }
    Btn { x: parent.width-confirm.width-186; cy: parent.height-52; width: 143; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn {
        id: confirm; x: parent.width-width-30; cy: parent.height-52; width: Math.max(155,implicitWidth)
        text: dialog.label; variant: dialog.destructive?4:1
        onClicked: { const fn=dialog.callback; dialog.finish(); if (fn) fn() }
    }
}
