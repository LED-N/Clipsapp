import QtQuick

DialogFrame {
    id: dialog
    objectName: "keyPanel"
    property int action
    property string current
    property string label
    property string input: ""
    property bool invalid: false
    panelWidth: 693; panelHeight: 344
    title: label
    subtitle: qsTr("Appuyez sur une touche seule ou sur une combinaison.")
    readonly property bool listening: studio.visible && studio.visibility!==Window.Minimized && studio.active
    onListeningChanged: studio.editingShortcut(listening)
    Component.onCompleted: studio.editingShortcut(listening)
    Component.onDestruction: studio.editingShortcut(false)
    Keys.onShortcutOverride: event=>event.accepted=true
    Keys.onPressed: event=>{
        if (event.key===Qt.Key_Escape) { event.accepted=true; dismiss(); return }
        event.accepted=true
        if (event.isAutoRepeat) return
        const name=prefs.keyName(prefs.shortcutKey(event.key,event.nativeScanCode),event.modifiers)
        if (!name) return
        input=name
        invalid=false
    }
    Rectangle {
        x: 32; y: 132; width: parent.width-64; height: 74; radius: ink.radius; color: ink.tint; border.color: ink.mix(ink.bg,ink.accent,.3)
        Txt { anchors.centerIn: parent; px: 25; weight: 600; tone: ink.accent; text: dialog.input?dialog.input.replace("Print",qsTr("Impr. écran")).split("+").join(" + "):qsTr("En attente…") }
    }
    Txt { x: 32; cy: 239; text: dialog.current?qsTr("Actuel   ·   ")+dialog.current.replace("Print",qsTr("Impr. écran")):qsTr("Aucun raccourci"); tone: ink.sub }
    Btn { x: 32; cy: 294; variant: 3; visible: dialog.action===4; text: qsTr("Utiliser Impr. écran"); icon: "keyboard"; onClicked: dialog.input="Print" }
    Btn { x: parent.width-342; cy: 294; width: 142; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn { objectName: "keyApply"; x: parent.width-186; cy: 294; width: 154; text: qsTr("Appliquer"); variant: 1; icon: "check"; available: !!dialog.input; onClicked: if (prefs.bind(dialog.action,dialog.input)) dialog.finish() }
}
