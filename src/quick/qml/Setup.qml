import QtQuick

Item {
    id: ui
    width: 760; height: 690
    focus: true
    readonly property var cfg: studio.setup
    property bool tabFocus: false
    property bool languageChosen: false
    function useLanguage(english) {
        studio.chooseLanguage(english)
        languageChosen=true
    }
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
        width: 760; height: 690
        scale: Math.min(ui.width/width,ui.height/height)
        Rectangle { anchors.fill: parent; color: ink.bg }
        Image { anchors.fill: parent; source: ink.land(ink.palette); sourceSize: Qt.size(380,345); visible: ink.landscape }
        Rectangle { anchors.fill: parent; color: "transparent"; border.color: ink.border }
        Item {
            width: parent.width; height: 68
            MouseArea { anchors.fill: parent; onPressed: studio.moveWindow() }
            Glyph { cx: 48; cy: 34; d: 31; name: "logo"; tone: ink.accent }
            Txt { id: brand; x: 76; cy: 34; text: ui.cfg.name; weight: 700; px: 17 }
            Rectangle {
                x: brand.x+brand.width+12; y: 21; height: 26; width: v.width+18; radius: 8; color: ink.tint
                Txt { id: v; x: 9; cy: 13; mono: true; text: "v"+ui.cfg.version; px: 13; tone: ink.accent; weight: 600 }
            }
            Row {
                visible: studio.phase===0 || (studio.phase===3 && !ui.languageChosen)
                anchors.right: parent.right; anchors.rightMargin: 85; y: 17; height: 34; spacing: 6
                Txt { cy: 17; px: 14; tone: ink.sub; text: qsTr("Langue") + "  " }
                Btn { objectName: "setupEnglish"; text: "English"; cy: 17; height: 34; width: 94
                      variant: i18n.english?2:3; onClicked: ui.useLanguage(true) }
                Btn { objectName: "setupFrench"; text: "Français"; cy: 17; height: 34; width: 99
                      variant: i18n.english?3:2; onClicked: ui.useLanguage(false) }
            }
            Btn { x: parent.width-66; cy: 34; height: 34; icon: "x"; variant: 3; available: studio.phase!==1
                tip: studio.phase===1?qsTr("Installation en cours"):qsTr("Fermer"); onClicked: studio.finish(false) }
        }
        Item {
            id: options
            objectName: "setupPanel"
            property bool login: ui.cfg.login
            property bool shortcut: ui.cfg.shortcut
            property string replay: ui.cfg.replay
            property string updates: ui.cfg.updates
            x: 34; width: parent.width-68; height: parent.height
            opacity: studio.phase===0?1:0; enabled: studio.phase===0; visible: opacity>0
            Behavior on opacity { NumberAnimation { duration: ink.ms(140) } }
            Txt {
                cy: 98; px: 30; weight: 700
                text: ui.cfg.migration?qsTr("Passer à la version installée"):ui.cfg.reinstall?qsTr("Mettre à jour l’installation"):qsTr("Installer ")+ui.cfg.name
            }
            Txt {
                cy: 135; px: 15; width: parent.width; tone: ink.sub
                text: ui.cfg.migration?qsTr("Après un démarrage réussi, seuls les fichiers du programme portable seront retirés.")
                    :ui.cfg.existing?qsTr("Vos choix actuels sont repris. Votre bibliothèque, vos thèmes et vos raccourcis sont conservés.")
                    :qsTr("Pour ce compte Windows. Vous pourrez modifier ces choix dans les réglages.")
            }
            Rectangle {
                id: startup
                y: 167; width: parent.width; height: 171; radius: ink.panel
                color: ink.soft; border.color: ink.line
                Repeater {
                    model: [
                        ["power",qsTr("Lancer avec Windows"),qsTr("L’application s’ouvre avec votre session Windows.")],
                        ["replay",qsTr("Activer le replay au lancement"),qsTr("Le replay est prêt dès l’ouverture de l’application.")],
                        ["apps",qsTr("Ajouter au menu Démarrer"),qsTr("Un raccourci permet de retrouver facilement l’application.")]
                    ]
                    delegate: Item {
                        required property int index
                        required property var modelData
                        width: startup.width; height: 57; y: index*57
                        Hairline { localScale: sheet.scale; visible: parent.index>0; x: 56; width: parent.width-76 }
                        Glyph { cx: 29; cy: 28; name: parent.modelData[0]; tone: ink.accent; d: 20 }
                        Txt { x: 56; cy: 28; weight: 600; text: parent.modelData[1] }
                        Btn {
                            objectName: "setupGames"
                            visible: parent.index===1 && ui.cfg.games
                            x: parent.width-width-90; height: 31; cy: 28; px: 13; icon: "pad"
                            text: qsTr("Jeux choisis"); variant: options.replay==="games"?2:3
                            tip: qsTr("Activer uniquement pour les jeux configurés")
                            onClicked: options.replay=options.replay==="games"?"off":"games"
                        }
                        Toggle {
                            objectName: ["setupLogin","setupReplay","setupShortcut"][parent.index]
                            cx: parent.width-42; cy: 28; tip: ink.tip(parent.modelData[1],parent.modelData[0],"",parent.modelData[2])
                            checked: parent.index===0?options.login:parent.index===1?options.replay==="launch":options.shortcut
                            onFlipped: value=>{
                                if (parent.index===0) options.login=value
                                else if (parent.index===1) options.replay=value?"launch":"off"
                                else options.shortcut=value
                            }
                        }
                    }
                }
            }
            Txt { cy: 370; small: true; text: qsTr("Mises à jour") }
            Txt { cy: 370; x: parent.width-width; tone: ink.muted; px: 13; visible: !ui.cfg.online; text: qsTr("Choix mémorisé · Canal hors ligne") }
            UpdateChoices { id: modes; y: 394; width: parent.width; value: options.updates; onChosen: value=>options.updates=value }
            Txt { cy: 493; tone: ink.sub; text: modes.help; px: 14; width: parent.width }
            Rectangle {
                id: locationCard
                y: 524; width: parent.width; height: 74; radius: ink.panel
                readonly property bool editable: !ui.cfg.reinstall
                readonly property bool hot: editable && picker.hover
                readonly property bool invalid: !!studio.locationError
                color: hot ? ink.hover : ink.soft
                border.color: invalid ? ink.alpha(ink.red,.75) : hot ? ink.alpha(ink.accent,.7) : ink.line
                Behavior on color { ColorAnimation { duration: ink.ms(155) } }
                Behavior on border.color { ColorAnimation { duration: ink.ms(155) } }
                Glyph {
                    objectName: "setupFolderIcon"
                    cx: 29; cy: 37; d: 22; name: "folder"; tone: locationCard.invalid?ink.red:ink.accent
                    scale: locationCard.hot?1+ink.travel(.08):1
                    Behavior on scale { NumberAnimation { duration: ink.ms(170); easing.type: Easing.OutCubic } }
                }
                Txt { x: 56; cy: 25; weight: 600; text: qsTr("Dossier de l’application") }
                Txt {
                    objectName: "setupFolderPath"
                    x: 56; cy: 49; px: 14; tone: ink.sub; elide: Text.ElideMiddle
                    width: (restore.visible?restore.x:browse.x)-x-12
                    text: studio.location
                }
                Rectangle {
                    id: browse; objectName: "setupBrowse"
                    x: parent.width-width-16; y: 18; height: 38; width: label.implicitWidth+30
                    radius: ink.radius; color: !locationCard.editable?"transparent":locationCard.hot?ink.mix(ink.soft,ink.accent,.23):ink.tint
                    scale: picker.pressed && locationCard.editable ? 1-ink.travel(.04) : 1
                    Behavior on color { ColorAnimation { duration: ink.ms(130) } }
                    Behavior on scale { NumberAnimation { duration: ink.ms(120); easing.type: Easing.OutCubic } }
                    Txt {
                        id: label; x: 15; cy: parent.height/2; px: 14; weight: 600
                        text: locationCard.editable?qsTr("Parcourir…"):qsTr("Conservé")
                        tone: locationCard.editable?ink.accent:ink.sub
                    }
                }
                Hit {
                    id: picker
                    keyboard: locationCard.editable
                    cursorShape: keyboard?Qt.PointingHandCursor:Qt.ArrowCursor
                    Accessible.role: keyboard?Accessible.Button:Accessible.StaticText
                    accessible: (keyboard?qsTr("Choisir le dossier de l’application. "):qsTr("Emplacement actuel. "))+studio.location
                    tip: ink.tip(keyboard?qsTr("Choisir le dossier de l’application"):qsTr("Dossier conservé pour la mise à jour"),"folder","",studio.location)
                    onClicked: if (locationCard.editable) studio.browse()
                }
                Btn {
                    id: restore; objectName: "setupDefault"
                    visible: locationCard.editable && studio.location!==ui.cfg.defaultLocation
                    x: browse.x-width-8; height: 38; cy: 37; variant: 3; icon: "undo"
                    tip: ink.tip(qsTr("Rétablir le dossier par défaut"),"undo","",ui.cfg.defaultLocation)
                    onClicked: studio.restoreLocation()
                }
            }
            Txt {
                x: 0; cy: 643; width: cancel.x-16; px: 14
                wrapMode: Text.Wrap
                tone: locationCard.invalid?ink.red:ink.sub
                text: studio.locationError || (!ui.languageChosen ? qsTr("Choisissez la langue en haut pour continuer.") : qsTr("Vos clips restent à leur emplacement actuel."))
            }
            Btn { id: cancel; objectName: "cancelSetup"; x: confirm.x-width-12; cy: 643; variant: 3; text: ui.cfg.migration?qsTr("Plus tard"):qsTr("Annuler"); onClicked: studio.finish(false) }
            Btn {
                id: confirm; objectName: "confirmSetup"; x: parent.width-width; cy: 643
                height: 46; inset: 23; variant: 1; icon: "box"; available: ui.languageChosen && !locationCard.invalid
                text: ui.cfg.reinstall?qsTr("Mettre à jour"):qsTr("Installer")
                onClicked: studio.submit(options.login,options.shortcut,options.replay,options.updates)
            }
        }
        Item {
            id: status
            anchors.fill: parent
            readonly property bool done: studio.phase===2
            readonly property bool error: studio.phase===3
            readonly property color tone: error?ink.red:ink.accent
            opacity: studio.phase===0?0:1; enabled: studio.phase!==0; visible: opacity>0
            Behavior on opacity { NumberAnimation { duration: ink.ms(260) } }
            transform: Translate { y: 34+(1-status.opacity)*ink.travel(12) }
            Rectangle {
                x: 329; y: 132; width: 102; height: 102; radius: 34; color: ink.mix(ink.bg,status.tone,.12)
                border.color: ink.alpha(status.tone,.26)
                scale: status.done?1.06:1
                Behavior on scale { NumberAnimation { duration: ink.ms(290); easing.type: Easing.OutBack } }
                Glyph { cx: 51; cy: 51; d: 46; tone: status.tone; name: status.done?"check":status.error?"warn":"box" }
            }
            Txt {
                cy: 292; x: (parent.width-width)/2; weight: 700; px: 30
                text: status.done?qsTr("Installation terminée"):status.error?qsTr("Installation interrompue"):qsTr("Installation en cours")
            }
            Txt {
                x: 78; cy: 355; width: parent.width-156; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                text: studio.detail || (ui.cfg.migration?qsTr("Vos clips restent à leur place. Le premier lancement validera le passage à la version installée."):qsTr("Vos préférences sont enregistrées pour ce compte Windows."))
                tone: ink.sub; px: 16
            }
            Rectangle {
                x: 130; y: 419; width: 500; height: 8; radius: 4; color: ink.line; visible: studio.phase===1
                Rectangle {
                    height: 8; radius: 4; width: Math.max(8,studio.progress*5)
                    color: ink.accent; gradient: ink.buttons?ink.buttonRamp:null
                    Behavior on width { NumberAnimation { duration: ink.ms(165); easing.type: Easing.OutQuad } }
                }
            }
            Row {
                x: (parent.width-width)/2; y: 453; height: 46; spacing: 12; visible: status.done || status.error
                Btn { text: qsTr("Fermer"); cy: 23; variant: status.error?0:3; onClicked: studio.finish(false) }
                Btn { text: qsTr("Ouvrir ")+ui.cfg.name; cy: 23; height: 46; inset: 24; icon: "open"; variant: 1; visible: status.done; onClicked: studio.finish(true) }
            }
        }
        Hint { id: bubble; z: 5 }
    }
}
