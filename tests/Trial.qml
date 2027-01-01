import QtQuick
import "qrc:/Studio"

Item {
    id: ui
    width: 760; height: 730
    focus: true
    readonly property int stage: studio.stage
    readonly property bool busy: stage===1 || stage===3 || stage===6
    readonly property bool deferred: stage===7
    property bool tabFocus: false
    StudioPalette { id: ink }
    function hint(item,spec) { if (bubble) bubble.queue(item,spec) }
    function unhint(item) { if (bubble) bubble.dismiss(item) }
    function refreshHint(item,spec) { if (bubble) bubble.updateText(item,spec) }
    Keys.onPressed: event=>{
        if (event.key===Qt.Key_Tab || event.key===Qt.Key_Backtab) tabFocus=true
        if (event.key===Qt.Key_Escape) { studio.finish(false); event.accepted=true }
    }
    TapHandler { onPressedChanged: if (pressed) ui.tabFocus=false }
    Item {
        id: sheet
        anchors.centerIn: parent
        width: 760; height: 730
        scale: Math.min(ui.width/width,ui.height/height)
        Rectangle { anchors.fill: parent; color: ink.bg; border.color: ink.border }
        Rectangle {
            width: parent.width; height: 40; color: ink.tint
            MouseArea { anchors.fill: parent; onPressed: studio.moveWindow() }
            Glyph { cx: 28; cy: 20; d: 17; name: "logo"; tone: ink.accent }
            Txt { x: 46; cy: 20; text: "Essai isolé"; tone: ink.accent; weight: 700; px: 14 }
            Txt { x: 139; cy: 20; text: "Dossiers temporaires  ·  Aucun changement sur ton compte Windows"; px: 13; tone: ink.text }
        }
        Loader {
            id: wizard
            y: 40; width: 760; height: 690
            active: ui.stage===2
            enabled: !studio.picking
            source: "qrc:/Studio/Setup.qml"
            onLoaded: item.forceActiveFocus()
        }
        Item {
            visible: ui.stage!==2
            y: 40; width: parent.width; height: 690
            MouseArea { width: parent.width; height: 66; onPressed: studio.moveWindow() }
            Glyph { cx: 48; cy: 35; d: 30; name: "logo"; tone: ink.accent }
            Txt { x: 75; cy: 35; px: 17; weight: 700; text: "Clipsapp" }
            Btn { x: 694; cy: 35; height: 34; icon: "x"; variant: 3; tip: "Fermer"; available: !ui.busy; onClicked: studio.close() }
            Item {
                visible: ui.stage===0
                x: 42; width: parent.width-84; height: parent.height
                Txt { cy: 116; px: 32; weight: 700; text: "Tester l’installation" }
                Txt { cy: 159; width: parent.width; px: 16; tone: ink.sub; text: "Choisis un parcours. Tu peux garder ta version de Clipsapp ouverte." }
                Repeater {
                    model: [
                        ["refresh","Depuis le portable","L’ancien moteur applique le ZIP local. Tu choisis ensuite quand installer la nouvelle version.","Tester la migration"],
                        ["box","Installation neuve","Essaie les options proposées à un nouveau compte, sans reprendre les réglages de ton PC.","Tester l’installation"]
                    ]
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        x: 0; y: 202+index*154; width: parent.width; height: 138; radius: ink.panel
                        color: ink.soft; border.color: ink.line
                        Rectangle {
                            x: 20; y: 22; width: 44; height: 44; radius: ink.radius; color: ink.tint
                            Glyph { cx: 22; cy: 22; d: 21; name: modelData[0]; tone: ink.accent }
                        }
                        Txt { x: 80; cy: 35; px: 19; weight: 700; text: modelData[1] }
                        Txt { x: 80; cy: 87; width: 333; px: 14; tone: ink.sub; text: modelData[2]; wrapMode: Text.Wrap }
                        Btn {
                            objectName: index===0?"fromPortable":"newInstall"
                            x: parent.width-width-22; cy: 69; height: 44; width: 193
                            variant: index===0?1:2; text: modelData[3]; onClicked: studio.start(index===0)
                        }
                    }
                }
                Txt { cy: 549; text: "Comment fonctionne l’essai"; small: true; tone: ink.accent }
                Txt {
                    cy: 607; width: parent.width-16; tone: ink.sub; px: 15; wrapMode: Text.Wrap
                    text: "Le moteur de mise à jour de la 0.8.5 applique le ZIP à une installation portable simulée. L’essai vérifie les fichiers et le démarrage puis retire le dossier temporaire à la fermeture."
                }
            }
            Item {
                visible: ui.busy || ui.stage===4 || ui.stage===5 || ui.deferred
                width: parent.width; height: parent.height
                readonly property bool failed: ui.stage===5
                readonly property color accent: failed?ink.red:ink.accent
                Rectangle {
                    x: 330; y: 114; width: 100; height: 100; radius: 32
                    color: ink.mix(ink.bg,parent.accent,.13); border.color: ink.alpha(parent.accent,.3)
                    Glyph { cx: 50; cy: 50; d: 45; tone: parent.parent.accent; name: ui.busy?"box":ui.stage===5?"warn":"check" }
                }
                Txt {
                    cy: 268; width: parent.width; px: 30; weight: 700; horizontalAlignment: Text.AlignHCenter
                    text: parent.failed?"Essai interrompu":ui.deferred?"Installation reportée":ui.stage===6?"Vérification du report":ui.stage===1?"Préparation des fichiers":ui.stage===3?"Installation d’essai":studio.migration?"Migration vérifiée":"Installation vérifiée"
                }
                Txt {
                    cy: 332; x: 84; width: parent.width-168; horizontalAlignment: Text.AlignHCenter
                    tone: ink.sub; px: 16; wrapMode: Text.Wrap
                    text: ui.deferred?"La copie portable mise à jour est prête. Le programme a vérifié que ton profil d’essai et le fichier de la bibliothèque sont restés intacts.":studio.detail || (studio.migration
                        ?"Le programme a repris le profil d’essai. Après le premier démarrage réussi, les fichiers de l’ancien portable ont été retirés. Le fichier témoin de la bibliothèque est intact."
                        :"Le nouveau programme a démarré dans le profil temporaire. Tes choix de démarrage, de replay, de raccourci et de mise à jour ont été vérifiés.")
                }
                Rectangle {
                    visible: ui.busy; x: 130; y: 409; width: 500; height: 8; radius: 4; color: ink.line
                    Rectangle {
                        width: parent.width*studio.progress/100; height: 8; radius: 4; color: ink.accent
                        Behavior on width { NumberAnimation { duration: ink.ms(225); easing.type: Easing.OutQuad } }
                    }
                }
                Rectangle {
                    x: 90; y: 405; height: 81; width: 580; radius: ink.panel; color: ink.soft
                    border.color: ink.line; visible: ui.stage===4
                    Txt { x: 18; cy: 25; text: "Dossier simulé"; tone: ink.accent; small: true }
                    Txt { x: 18; cy: 53; width: parent.width-36; text: studio.location; px: 14; elide: Text.ElideMiddle }
                }
                Row {
                    x: (parent.width-width)/2; y: 522; height: 46; spacing: 10; visible: !ui.busy
                    Btn { cy: 23; text: "Fermer"; variant: 3; visible: !ui.deferred; onClicked: studio.close() }
                    Btn { cy: 23; objectName: "again"; text: "Autre essai"; icon: "refresh"; variant: ui.deferred?3:1; onClicked: studio.finish(false) }
                    Btn { cy: 23; objectName: "resume"; text: "Reprendre"; icon: "box"; variant: 1; visible: ui.deferred; onClicked: studio.resume() }
                }
                Txt {
                    x: 55; width: parent.width-110; cy: 624; px: 14; tone: ink.sub; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                    text: ui.deferred?"Dans l’application portable, tu peux rouvrir l’assistant dans Réglages → Système.":ui.busy?"Seuls les fichiers temporaires de cet essai sont utilisés.":"Pour installer Clipsapp sur ton compte, ouvre le setup depuis le dossier de livraison."
                }
            }
        }
        Rectangle {
            anchors.fill: parent; visible: studio.picking; color: "#b0000000"
            MouseArea { anchors.fill: parent; onClicked: studio.selectFolder(studio.destination) }
            Rectangle {
                anchors.centerIn: parent; width: 604; height: 350; radius: ink.panel; color: ink.bg; border.color: ink.border
                MouseArea { anchors.fill: parent }
                Txt { x: 24; cy: 37; weight: 700; px: 23; text: "Dossier d’essai" }
                Btn { x: parent.width-56; cy: 36; variant: 3; icon: "x"; height: 32; tip: "Annuler"; onClicked: studio.selectFolder(studio.destination) }
                Txt { x: 24; cy: 75; tone: ink.sub; px: 14; text: "Ces chemins sont simulés. Le vrai setup ouvre le sélecteur Windows." }
                Repeater {
                    model: ["Proposition par défaut","Dossier contenant d’autres applications","Dossier vide de ton choix"]
                    delegate: Rectangle {
                        required property int index
                        required property string modelData
                        objectName: "folder-"+index
                        y: 106+index*73; x: 22; height: 64; width: parent.width-44; radius: ink.radius
                        readonly property bool current: studio.destination===index
                        color: current?ink.tint:tap.hover?ink.hover:ink.soft
                        border.color: current?ink.accent:ink.line
                        Glyph { cx: 27; cy: 32; name: "folder"; tone: ink.accent; d: 19 }
                        Txt { x: 51; cy: 21; text: modelData; weight: 600 }
                        Txt { x: 51; cy: 44; text: studio.display(index); tone: ink.sub; px: 13 }
                        Hit { id: tap; accessible: modelData; onClicked: studio.selectFolder(index) }
                    }
                }
            }
        }
        Hint { id: bubble; z: 5 }
    }
}
