import QtQuick

DialogFrame {
    id: dialog
    objectName: "updatePanel"
    panelWidth: 752
    panelHeight: info.portable?535:465
    title: qsTr("Mises à jour et installation")
    readonly property var info: studio.distribution
    readonly property bool offered: info.phase==="available"
    readonly property bool ready: info.phase==="ready"
    readonly property bool busy: info.busy
    readonly property bool downloading: info.phase==="downloading"
    readonly property bool unpacking: info.phase==="unpacking"
    readonly property color stateTone: info.error?ink.red:ready || offered?ink.accent:ink.sub
    property string preference: studio.options.updateMode
    readonly property bool pending: preference!==studio.options.updateMode
    readonly property string titleLine: !info.online?qsTr("Canal hors ligne"):info.error?qsTr("Vérification interrompue")
        :ready?"Version "+info.target+qsTr(" prête"):offered?"Version "+info.target+qsTr(" disponible")
        :downloading?qsTr("Téléchargement    ")+Math.floor(100*info.progress)+qsTr(" %"):unpacking?qsTr("Vérification des fichiers")
        :info.phase==="checking"?qsTr("Recherche de mises à jour"):info.checked?qsTr("Votre application est à jour"):qsTr("Vérifier cette version")
    readonly property string detailLine: !info.online?qsTr("Votre préférence est conservée. Cette copie ne vérifie pas les mises à jour.")
        :info.error || (ready && info.installPending?qsTr("Redémarrage dès la fin des activités en cours.")
        :ready?(info.automatic?qsTr("Installation à la prochaine fermeture complète."):qsTr("Vous pouvez installer la mise à jour maintenant."))
        :offered?(info.waiting?qsTr("Téléchargement au repos ou en quittant."):ink.bytes(info.bytes)+qsTr(" à télécharger."))
        :downloading?ink.bytes(info.bytes*info.progress)+qsTr(" sur ")+ink.bytes(info.bytes):unpacking?qsTr("Contrôle de la version et du démarrage isolé.")
        :info.phase==="checking"?qsTr("Consultation des versions publiées."):qsTr("Votre bibliothèque et vos réglages sont conservés."))
    Txt { x: 32; cy: 92; px: 15; tone: ink.sub; text: "Version "+studio.version+"     ·     "+(dialog.info.installed?qsTr("Installée pour ce compte"):dialog.info.portable?qsTr("Édition portable"):qsTr("Édition locale")) }
    Rectangle {
        x: 32; y: 121; width: parent.width-64; height: 94
        color: ink.pan; radius: ink.radius; border.color: ink.line
        Glyph { cx: 28; cy: 31; d: 19; name: dialog.info.error?"warn":dialog.ready?"check":dialog.info.online?"refresh":"info"; tone: dialog.stateTone }
        Txt { x: 50; cy: 30; text: dialog.titleLine; weight: 600; px: 16; tone: dialog.stateTone }
        Txt { x: 50; cy: 60; width: (action.visible?action.x:parent.width)-x-16; tone: ink.sub; text: dialog.detailLine; px: 14
            Hit { keyboard: false; cursorShape: Qt.ArrowCursor; tip: parent.truncated?dialog.detailLine:"" } }
        Rectangle {
            visible: dialog.downloading || dialog.unpacking; x: 50; y: 78; height: 4; radius: 2; width: action.x-x-22; color: ink.line
            Rectangle {
                width: Math.min(1,dialog.info.progress)*parent.width; height: 4; radius: 2; color: ink.accent
                Behavior on width { NumberAnimation { duration: ink.ms(135); easing.type: Easing.OutQuad } }
            }
        }
        Btn {
            id: action; objectName: "update-action"; cy: 47; x: parent.width-width-15; visible: dialog.info.online
            variant: dialog.busy?0:dialog.ready || dialog.offered?1:2
            available: !dialog.pending || dialog.busy || dialog.info.installPending
            tip: dialog.pending?qsTr("Enregistrez d’abord votre préférence."):dialog.offered?qsTr("Clipsapp redémarrera automatiquement après la mise à jour."):""
            text: dialog.busy || dialog.info.installPending?qsTr("Annuler"):dialog.ready?qsTr("Installer et relancer"):dialog.offered?qsTr("Mettre à jour"):qsTr("Vérifier")
            icon: dialog.busy || dialog.info.installPending?"x":dialog.ready?"box":dialog.offered?"save":"refresh"
            onClicked: studio.updateAction()
        }
    }
    Txt { x: 32; cy: 248; small: true; text: qsTr("Préférence de mise à jour") }
    UpdateChoices {
        id: choices; x: 32; y: 271; width: parent.width-64
        value: dialog.preference
        onChosen: value=>dialog.preference=value
    }
    Txt {
        x: 32; cy: 369; width: parent.width-64; px: 14; tone: ink.sub
        text: dialog.preference==="auto" && dialog.info.portable && dialog.info.online
            ?qsTr("L’installation automatique sera active après le passage à la version installée."):choices.help
    }
    Item {
        x: 32; y: 405; height: 50; width: parent.width-64; visible: dialog.info.portable
        Txt { cy: 13; text: qsTr("Installer pour ce compte"); weight: 600 }
        Txt { cy: 36; text: qsTr("L’assistant reprendra vos réglages et votre bibliothèque."); tone: ink.sub; px: 14 }
        Btn {
            x: parent.width-width; cy: 24; text: qsTr("Ouvrir l’assistant"); icon: "box"; variant: 2
            available: !dialog.pending && !dialog.busy && !dialog.ready
            tip: dialog.pending?qsTr("Enregistrez d’abord votre préférence."):qsTr("Fermer Clipsapp et choisir les options d’installation")
            onClicked: {
                dialog.finish()
                ui.confirm(qsTr("Ouvrir l’assistant ?"),qsTr("L’application va se fermer. La copie portable sera retirée uniquement après une installation et un premier démarrage réussis."),qsTr("Continuer"),()=>studio.installPortable(),false)
            }
        }
    }
    Btn {
        x: parent.width-width-32; cy: parent.height-42; objectName: "update-save"
        text: dialog.pending?qsTr("Enregistrer ce choix"):qsTr("Fermer"); icon: dialog.pending?"check":""
        variant: dialog.pending?1:0; inset: 20
        onClicked: if (!dialog.pending || studio.saveUpdateMode(dialog.preference)) dialog.finish()
    }
    Btn { x: 22; cy: parent.height-42; variant: 3; text: qsTr("Journal des versions"); icon: "history"; onClicked: {dialog.finish(); ui.go(26)} }
}
