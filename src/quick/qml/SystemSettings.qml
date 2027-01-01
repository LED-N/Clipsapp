import QtQuick

Item {
    id: systemPage
    readonly property var info: prefs.captureInfo
    readonly property var disk: studio.disk
    readonly property var options: studio.options
    readonly property bool memory: studio.profile.replay.storage==="memory"
    readonly property bool newPath: info.folder!==studio.library
    Group {
        id: library
        width: 591+(parent.width-1147)/2; height: parent.height
        title: qsTr("Bibliothèque locale"); icon: "storage"
        Txt { x: 25; cy: 122; small: true; text: qsTr("Dossier des clips et des captures") }
        Btn {
            id: directory
            x: 25; cy: 180; width: parent.width-236; caret: true; alignLeft: true; text: systemPage.info.folder
            tip: text
            onClicked: ui.menu(directory,[{icon:"folder",text:qsTr("Ouvrir le dossier des clips")},{icon:"image",text:qsTr("Ouvrir les captures")},{icon:"edit",text:qsTr("Saisir un chemin")}],i=>{
                if (i===2) ui.openSheet("NamePanel",{title:qsTr("Bibliothèque locale"),label:qsTr("Chemin absolu du dossier"),limit:1024,value:systemPage.info.folder,callback:path=>prefs.set("library",path)})
                else studio.reveal(i?systemPage.info.shots:systemPage.info.folder)
            },width)
        }
        Btn { x: parent.width-196; cy: 180; width: 171; icon: "folder"; text: qsTr("Parcourir"); onClicked: prefs.chooseFolder() }
        Txt { x: 25; cy: 235; small: true; text: qsTr("Captures d’écran") }
        SetRow {
            objectName: "copy-screenshots"; cy: 303; inset: 25
            label: qsTr("Copier aussi dans le presse-papiers")
            check: systemPage.options.screenshots.copyToClipboard
            tip: ink.tip(qsTr("Copier l’image"),"copy","",qsTr("Le PNG reste enregistré dans le dossier. Collez l’image avec Ctrl + V."))
            onFlipped: v=>prefs.set("screenshotToClipboard",v)
        }
        Txt {
            x: 25; cy: 262; px: 14; text: systemPage.info.shots; tone: ink.accent; mono: true
            width: parent.width-50; elide: Text.ElideMiddle
            Hit { tip: ink.tip(qsTr("Ouvrir le dossier"),"folder","",systemPage.info.shots); onClicked: studio.reveal(systemPage.info.shots) }
        }
        Hairline { localScale: systemPage.parent?.scale || 1; x: 22; y: 338; width: parent.width-45 }
        Txt { x: 25; cy: 370; px: 21; weight: 650; text: qsTr("Disque local (")+(systemPage.disk.root||"—").replace(/\\$/,"")+")" }
        Txt { x: parent.width-width-24; cy: 372; mono: true; px: 16; tone: ink.sub; text: (systemPage.disk.free||"—")+qsTr(" libres") }
        StorageGauge { x: 28; cy: 417; width: parent.width-56; disk: systemPage.disk }
        Txt { x: 25; cy: 448; text: qsTr("Le nouveau dossier sera analysé après enregistrement."); tone: ink.accent; px: 14; visible: systemPage.newPath }
        SetRow { cy: 501; inset: 25; label: qsTr("Tampon du replay") }
        Choice { x: parent.width-197; width: 172; cy: 501; options: [qsTr("Mémoire"),qsTr("Disque")]; current: systemPage.memory?0:1; available: !studio.capture.busy; onPicked: i=>prefs.set("storage",i?"disk":"memory") }
        Btn { x: 25; cy: 559; width: parent.width-50; text: systemPage.info.diskFolder; alignLeft: true; icon: "folder"
            visible: !systemPage.memory; available: !studio.capture.busy; tip: ink.tip(qsTr("Dossier du tampon"),"folder","",text); onClicked: prefs.chooseFolder(true) }
        Btn { x: 26; cy: parent.height-78; width: parent.width-52; text: qsTr("Gérer l’espace et les copies"); icon: "compress"; variant: 2; onClicked: ui.go(5) }
    }
    Group {
        x: library.width+21; width: parent.width-x; height: parent.height
        title: "Windows"; icon: "monitor"
        Txt { x: parent.width-285; cy: 39; px: 14; width: 96; tone: ink.sub; text: qsTr("Langue") }
        Choice {
            objectName: "interface-language"; x: parent.width-188; cy: 39; width: 162; height: 38
            options: ["English","Français"]
            current: systemPage.options.language==="en"?0:1
            tip: qsTr("Langue de l’application")
            onPicked: i=>prefs.set("language",i===0?"en":"fr")
        }
        SetRow { cy: 119; inset: 26; label: qsTr("Démarrer avec Windows"); check: systemPage.options.startup.atLogin; onFlipped: v=>prefs.set("launchAtLogin",v) }
        SetRow { cy: 177; inset: 26; label: qsTr("Lancer dans la zone de notification"); check: !systemPage.options.startup.visible
            tip: qsTr("Au démarrage de Windows, ouvrir Clipsapp en arrière-plan."); onFlipped: v=>prefs.set("launchVisible",!v) }
        SetRow { cy: 235; inset: 26; label: qsTr("Garder actif à la fermeture"); check: systemPage.options.closeToTray; onFlipped: v=>prefs.set("closeToTray",v) }
        SetRow { cy: 293; inset: 26; label: qsTr("Raccourci du menu Démarrer"); check: systemPage.options.startMenuShortcut; onFlipped: v=>prefs.set("startMenuShortcut",v) }
        Hairline { localScale: systemPage.parent?.scale || 1; x: 24; y: 331; width: parent.width-47 }
        Txt { x: 26; cy: 370; weight: 600; text: qsTr("Suppression par défaut") }
        Choice {
            objectName: "deletion-mode"; x: parent.width-308; width: 282; cy: 370
            options: [qsTr("Mettre à la corbeille"),qsTr("Supprimer définitivement")]
            current: systemPage.options.permanentDelete?1:0
            onPicked: i=>prefs.set("permanentDelete",i===1)
        }
        Txt {
            x: 26; cy: 409; width: parent.width-52; px: 14; tone: ink.sub
            text: systemPage.options.permanentDelete?qsTr("Suppr • 5 secondes pour annuler avec Ctrl + Z."):qsTr("Suppr • Récupération dans la Corbeille Windows.")
        }
        Hairline { localScale: systemPage.parent?.scale || 1; x: 24; y: 439; width: parent.width-47 }
        Txt { x: 27; cy: 478; small: true; text: studio.title+"   /   "+studio.version; tone: ink.accent }
        Btn { x: 26; cy: 526; width: parent.width-52; text: qsTr("Diagnostic et performances"); icon: "diagnostic"; onClicked: ui.go(20,4) }
        Btn { x: 26; cy: 584; width: parent.width-52; text: qsTr("Journal des versions"); icon: "history"; onClicked: ui.go(26) }
        Btn {
            objectName: "settings-updates"
            x: 26; cy: 642; width: parent.width-52; icon: "refresh"
            readonly property var update: studio.distribution
            text: update.phase==="ready"?qsTr("Installer la version ")+update.target:update.phase==="available"?qsTr("Nouvelle version disponible"):qsTr("Mises à jour et installation")
            variant: update.phase==="ready" || update.phase==="available"?2:0
            onClicked: ui.openSheet("UpdatePanel")
        }
    }
}
