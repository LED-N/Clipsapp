import QtQuick

DialogFrame {
    id: dialog
    property int destination
    property int detail: 0
    property var leave
    property string discard: qsTr("Abandonner")
    property string save: qsTr("Enregistrer")
    property var accept: ()=>studio.saveConfig(false)
    property var reject: ()=>studio.revertConfig()
    title: qsTr("Enregistrer les modifications ?")
    subtitle: qsTr("Les réglages ont été modifiés depuis le dernier enregistrement.")
    panelWidth: 657; panelHeight: 208
    function proceed(keep) {
        if ((keep?accept():reject())===false) return
        const action=leave, dest=destination, sub=detail
        finish()
        if (action) action()
        else ui.go(dest,sub,true)
    }
    Btn { x: 32; cy: 158; width: 133; text: qsTr("Annuler"); variant: 3; onClicked: dialog.dismiss() }
    Btn { x: 187; cy: 158; width: 191; text: dialog.discard; onClicked: dialog.proceed(false) }
    Btn { x: 389; cy: 158; width: 236; variant: 1; icon: "check"; text: dialog.save; onClicked: dialog.proceed(true) }
}
