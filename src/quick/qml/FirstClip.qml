import QtQuick

Item {
    id: empty
    objectName: "first-clip"
    readonly property real center: (width-90)/2
    readonly property int duration: studio.profile.replay?.durationSeconds||60
    readonly property string shortcut: ink.shortcut(studio.capture.replayKey)
    readonly property string interval: duration===60?qsTr("la dernière minute"):qsTr("les %1 dernières secondes").arg(duration)
    Txt { x: 30; cy: 74; text: qsTr("Bibliothèque"); px: 34; weight: 700 }
    Item {
        x: empty.center; y: Math.min(0,(empty.height-928)/2)
        Glyph { cx: 0; cy: 264; d: 76; name: "logo"; tone: ink.accent }
        Txt { x: -width/2; cy: 382; px: 39; weight: 700; text: qsTr("Votre premier clip") }
        Txt {
            x: -width/2; cy: 450; px: 19; tone: ink.sub
            text: (studio.capture.active?qsTr("Utilisez %1 pour garder %2."):qsTr("Activez le replay, puis utilisez %1 pour garder %2.")).arg(empty.shortcut||qsTr("le bouton de sauvegarde")).arg(empty.interval)
        }
        Txt { x: -width/2; cy: 489; px: 19; tone: ink.sub; text: qsTr("Vous pouvez aussi ouvrir un dossier de vidéos déjà présent sur ce PC.") }
        Btn { x: -314; cy: 592; width: 305; height: 54; icon: "open"; text: qsTr("Choisir un dossier"); onClicked: ui.go(6,4) }
        Btn { x: 12; cy: 592; width: 305; height: 54; icon: "history"; text: qsTr("Configurer le replay"); variant: 1; onClicked: ui.go(6,0) }
    }
}
