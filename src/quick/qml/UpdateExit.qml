import QtQuick

Rectangle {
    id: ui
    width: 528; height: 245
    color: ink.bg; border.color: ink.border
    focus: true
    readonly property var stateInfo: studio.distribution
    readonly property bool verifying: stateInfo.phase==="unpacking" || stateInfo.phase==="ready"
    property bool tabFocus: false
    function unhint() {}
    function hint() {}
    function refreshHint() {}
    function skip() { ui.Window.window.hide() }
    StudioPalette { id: ink }
    Keys.onPressed: event=>{
        if (event.key===Qt.Key_Escape) { event.accepted=true; skip() }
        if (event.key===Qt.Key_Tab || event.key===Qt.Key_Backtab) tabFocus=true
    }
    MouseArea { width: parent.width; height: 67; onPressed: ui.Window.window.startSystemMove() }
    Glyph { cx: 43; cy: 42; d: 28; name: "logo"; tone: ink.accent }
    Txt { x: 70; cy: 42; px: 20; weight: 650; text: qsTr("Mise à jour de Clipsapp") }
    Badge { x: parent.width-width-29; cy: 42; text: "v"+ui.stateInfo.target }
    Txt { x: 30; cy: 91; text: ui.verifying?qsTr("Vérification des fichiers et du démarrage"):qsTr("Téléchargement avant de quitter"); weight: 600 }
    Txt { x: parent.width-width-30; cy: 91; mono: true; px: 14; tone: ink.accent
        text: ui.verifying?"":Math.floor(ui.stateInfo.progress*100)+qsTr(" %") }
    Rectangle {
        x: 30; y: 116; width: parent.width-60; height: 7; radius: 4; color: ink.line
        Rectangle {
            height: 7; radius: 4; color: ink.accent
            visible: !ui.verifying
            width: Math.max(7,parent.width*Math.min(1,ui.stateInfo.progress))
            Behavior on width { NumberAnimation { duration: ink.ms(135); easing.type: Easing.OutQuad } }
        }
        Rectangle {
            id: progress
            visible: ui.verifying
            height: 7; radius: 4; width: parent.width*.32; color: ink.accent
            SequentialAnimation on x {
                running: progress.visible && ink.animate
                loops: Animation.Infinite
                NumberAnimation { to: progress.parent.width-progress.width; duration: 930; easing.type: Easing.InOutSine }
                NumberAnimation { to: 0; duration: 930; easing.type: Easing.InOutSine }
            }
        }
    }
    Txt { x: 30; cy: 148; tone: ink.sub; px: 14; text: qsTr("L’application se fermera sans redémarrer.") }
    Btn { x: parent.width-width-29; cy: 201; text: qsTr("Quitter sans mettre à jour"); icon: "x"; variant: 5
        objectName: "skipUpdate"; onClicked: ui.skip() }
}
