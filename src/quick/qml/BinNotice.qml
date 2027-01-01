import QtQuick

Panel {
    id: bin
    readonly property int count: studio.pendingTrash
    readonly property bool shown: count>0
    objectName: "pending-trash"
    property real fraction: 1
    enabled: shown
    visible: opacity>0; opacity: shown?1:0
    onCountChanged: if (count) { fraction=1; expiry.restart() } else expiry.stop()
    NumberAnimation { id: expiry; target: bin; property: "fraction"; from: 1; to: 0; duration: 5000 }
    width: 522; height: 84; x: parent.width-width-26; y: 90
    fill: ink.mix(ink.bg,ink.text,.105)
    border.color: ink.border
    Behavior on opacity { NumberAnimation { duration: ink.ms(140) } }
    Glyph { cx: 31; cy: 40; name: "trash"; tone: ink.red; d: 22 }
    readonly property bool originals: studio.pendingOriginals>0 && studio.pendingOriginals===count
    readonly property bool keys: ui.page!==4 && !ui.typing
    Txt { x: 58; cy: 25; text: (bin.originals?(bin.count===1?qsTr("Suppression de l’original dans "):qsTr("Suppression des originaux dans ")):qsTr("Suppression définitive dans "))+Math.max(1,Math.ceil(5*bin.fraction))+" s"; px: 16; weight: 600 }
    Txt { x: 58; cy: 51; text: studio.pendingTrash+(studio.pendingTrash===1?qsTr(" fichier"):qsTr(" fichiers"))+(bin.keys?qsTr("   ·   Ctrl + Z pour annuler"):""); tone: ink.sub; px: 14 }
    Btn { objectName: "undo-delete"; x: parent.width-143; width: 126; cy: 40; text: qsTr("Annuler", "undo"); icon: "undo"; variant: 2; onClicked: studio.undoTrash() }
    Rectangle {
        x: 14; y: parent.height-6; height: 2; radius: 1; color: ink.red
        width: (bin.width-28)*bin.fraction
    }
    Shortcut { sequence: "Ctrl+Z"; enabled: bin.shown && bin.keys; onActivated: studio.undoTrash() }
}
