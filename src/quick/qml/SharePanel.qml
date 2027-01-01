import QtQuick

DialogFrame {
    id: share
    objectName: "share-panel"
    required property var paths
    required property string identity
    readonly property bool single: paths.length===1
    readonly property var media: single ? clips.item(paths[0]) : null
    readonly property var details: media?.details || ({})
    readonly property bool ready: !!media && media.fileKey===identity && (clips.single===media || ui.page===5) &&
                                  deck.ready && deck.path===paths[0] && !deck.editing.reducing
    readonly property bool hasAudio: ready && (deck.editing.tracks||[]).some(t=>!t.muted && t.volume>0)
    readonly property bool done: webShare.phase==="ready"
    readonly property bool failed: webShare.phase==="failed"
    readonly property bool stopped: webShare.phase==="cancelled"
    readonly property bool sending: webShare.phase==="upload"
    readonly property bool live: webShare.busy
    property bool catbox: false
    readonly property string host: catbox?"Catbox":"GoFile"
    readonly property bool oversized: catbox && (webShare.tooLarge || details.bytes>webShare.catboxLimit)
    property bool fitting: false
    function send() {
        if (!ready || work.running) return
        // Capture the choice before start() resets a previous oversize error.
        fitting=oversized
        work.publishClip(paths[0],identity,withSound && hasAudio,catbox?"catbox":"gofile",fitting)
    }
    readonly property string retention: catbox?qsTr("Suppression après 2 ans sans consultation.")
                                             :qsTr("Suppression après 10 jours sans téléchargement.")
    function choose(value) {
        if (live || done || catbox===value) return
        catbox=value
        if (failed || stopped) webShare.reset()
    }
    function clearError() { if (failed || stopped) webShare.reset() }
    onWithSoundChanged: clearError()
    property bool withSound: true
    property bool copied: false
    property bool manual: false
    cancellable: !live
    panelWidth: 708
    panelHeight: !single?339:live?445:done?506:failed||stopped||oversized?636:572
    Behavior on panelHeight { NumberAnimation { duration: ink.ms(225); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
    title: done?qsTr("Lien de lecture prêt"):live?(sending?qsTr("Envoi sur %1").arg(host):qsTr("Préparation du clip")):
           single?qsTr("Partager le clip"):qsTr("Partager la sélection")
    subtitle: single?"":paths.length+qsTr(" clips sélectionnés")
    function discord() {
        const batch=share.paths.slice()
        share.dismiss()
        ui.share(batch)
    }
    function copy() {
        copied=webShare.copyLink()
        if (!copied) { manual=true; link.forceActiveFocus(); link.selectAll() }
    }
    Panel {
        x: 30; y: 87; width: parent.width-60; height: 98
        visible: share.single; fill: ink.pan
        Preview { x: 12; y: 13; width: 128; height: 72; radius: 9; media: share.media; icon: false }
        Txt { x: 159; cy: 32; width: parent.width-179; text: share.details.name||qsTr("Clip"); weight: 650; px: 19 }
        Txt {
            x: 159; cy: 65; width: parent.width-179; tone: ink.sub
            text: (share.ready?ink.duration(deck.length)+"   ·   ":"")+"MP4   ·   H.264"+
                  (share.done||share.live?(webShare.size?"   ·   "+webShare.size:""):
                   (share.ready?("   ·   "+share.details.size+(share.details.draft?qsTr("   ·   Montage actuel"):"")):qsTr("   ·   Analyse…")))
        }
    }
    Item {
        x: 30; y: 201; width: parent.width-60; height: parent.height-y
        visible: share.single && !share.live && !share.done
        Txt { cy: 12; small: true; text: qsTr("Envoyer sur"); tone: ink.accent }
        Row {
            y: 37; width: parent.width; height: 97; spacing: 12
            Repeater {
                model: 2
                delegate: Rectangle {
                    id: hostCard
                    required property int index
                    readonly property bool cat: index===1
                    readonly property bool selected: cat===share.catbox
                    objectName: cat?"host-catbox":"host-gofile"
                    width: (parent.width-12)/2; height: parent.height; radius: ink.radius
                    border.color: selected?ink.accent:ink.border
                    color: selected?ink.tint:chooseHost.hover?ink.hover:ink.pan
                    Behavior on color { ColorAnimation { duration: ink.ms(120) } }
                    Txt { x: 16; cy: 26; text: hostCard.cat?"Catbox":"GoFile"; px: 18; weight: 650; tone: hostCard.selected?ink.accent:ink.text }
                    Glyph { cx: parent.width-25; cy: 26; visible: hostCard.selected; name: "check"; tone: ink.accent; d: 18 }
                    Txt { x: 16; cy: 53; width: parent.width-28; px: 14; text: hostCard.cat?qsTr("Lien vidéo direct · 200 Mo maximum"):qsTr("Lecture dans le navigateur") }
                    Txt { x: 16; cy: 75; width: parent.width-28; px: 13; tone: ink.sub; text: hostCard.cat?qsTr("Retrait après 2 ans sans consultation"):qsTr("Retrait après 10 jours sans téléchargement") }
                    Hit { id: chooseHost; accessible: hostCard.cat?"Catbox":"GoFile"; Accessible.role: Accessible.RadioButton; Accessible.checked: hostCard.selected
                          onClicked: share.choose(hostCard.cat) }
                }
            }
        }
        Txt { cy: 159; width: parent.width; px: 14; tone: ink.sub; wrapMode: Text.Wrap
              text: qsTr("Toute personne disposant du lien pourra lire ou télécharger la vidéo. L’original reste sur ce PC.") }
        SetRow {
            objectName: "share-audio"; cy: 208; inset: 0
            label: !share.ready?qsTr("Son du montage"):share.hasAudio?qsTr("Inclure le son du montage"):qsTr("Aucune piste audible")
            enabled: share.hasAudio
            tip: ink.tip(qsTr("Son de la vidéo"),"speaker","",qsTr("Les pistes actives sont mixées. Désactivez cette option pour envoyer une vidéo muette."))
            check: share.hasAudio && share.withSound
            onFlipped: v=>share.withSound=v
        }
        Hairline { y: 235; width: parent.width }
        Txt {
            objectName: "share-warning"
            visible: share.failed || share.stopped || share.oversized; cy: 276; width: parent.width
            wrapMode: Text.Wrap; maximumLineCount: 3; tone: share.failed && !webShare.tooLarge?ink.red:share.oversized?ink.gold:ink.sub
            text: share.failed?webShare.problem:share.stopped?qsTr("Envoi annulé. Le fichier local est conservé."):
                  qsTr("Cette vidéo dépasse 200 Mo. Clipsapp peut compresser une copie pour Catbox et réduire sa résolution si nécessaire. L’original restera intact.")
        }
        Btn {
            objectName: "share-send"; x: parent.width-width; width: share.oversized?285:233; height: 46; cy: parent.height-82
            icon: "share"; variant: 1
            text: share.oversized?qsTr("Compresser et envoyer"):share.failed?qsTr("Réessayer sur %1").arg(share.host):qsTr("Envoyer sur %1").arg(share.host)
            available: share.ready && !work.running
            onClicked: share.send()
        }
        Txt {
            x: parent.width-350; width: 350; horizontalAlignment: Text.AlignRight; cy: parent.height-35
            px: 13; tone: ink.sub
            text: !share.ready && !!deck.error?qsTr("Clip indisponible"): !share.catbox?qsTr("Un lien public sera créé."):
                  share.oversized?qsTr("Catbox · Copie de 200 Mo maximum") :
                  qsTr("Taille du MP4 vérifiée avant l’envoi.")
        }
    }
    Item {
        x: 30; y: 0; width: parent.width-60; height: parent.height
        visible: !share.live && !share.done
        Txt { visible: !share.single; cy: 162; wrapMode: Text.Wrap; tone: ink.sub; width: parent.width
              text: qsTr("GoFile et Catbox acceptent un clip à la fois dans Clipsapp. Pour cette sélection, vous pouvez préparer des copies locales pour Discord.") }
        Btn {
            objectName: "share-discord"
            cy: parent.height-82; height: 46; width: share.single?233:286
            text: share.single?qsTr("Copie pour Discord"):qsTr("Copies pour Discord"); icon: "export"; variant: share.single?0:1
            onClicked: share.discord()
        }
        Txt { cy: parent.height-35; px: 13; tone: ink.sub; text: qsTr("Sur ce PC, sans envoi en ligne.") }
    }
    Item {
        x: 30; y: 211; width: parent.width-60; height: parent.height-y; visible: share.live
        Txt { cy: 25; text: share.sending?(webShare.progress===100?qsTr("Validation du lien…"):qsTr("Transfert de la copie MP4")):share.fitting?qsTr("Compression pour Catbox"):qsTr("Création d’une copie compatible"); weight: 600; px: 17 }
        Txt { cy: 25; x: parent.width-width; text: webShare.progress+" %"; px: 22; mono: true; tone: ink.accent }
        Rectangle {
            y: 58; height: 8; width: parent.width; radius: 4; color: ink.line
            Rectangle {
                height: parent.height; width: parent.width*webShare.progress/100; radius: 4; color: ink.accent
                Behavior on width { enabled: webShare.progress>0; NumberAnimation { duration: ink.ms(110); easing.type: Easing.OutQuad } }
            }
        }
        Txt { cy: 106; width: parent.width; wrapMode: Text.Wrap; text: share.sending?qsTr("Le lien s’affichera après confirmation de %1.").arg(share.host):share.catbox?qsTr("L’envoi sur Catbox aura lieu uniquement si la copie ne dépasse pas 200 Mo."):qsTr("La copie sera envoyée sur GoFile dès qu’elle sera prête."); tone: ink.sub }
        Btn { objectName: "share-cancel"; x: parent.width-width; cy: parent.height-54; width: 175; text: qsTr("Annuler"); variant: 4; onClicked: webShare.cancel() }
    }
    Item {
        x: 30; y: 206; width: parent.width-60; height: parent.height-y; visible: share.done
        opacity: visible?1:0
        Behavior on opacity { NumberAnimation { duration: ink.ms(180) } }
        Glyph { cx: 11; cy: 20; name: "check"; tone: ink.accent; d: 21 }
        Txt { x: 33; cy: 20; text: qsTr("Vidéo disponible sur %1").arg(share.host); tone: ink.accent; weight: 650; px: 17 }
        Rectangle {
            y: 50; width: parent.width; height: 52; radius: ink.radius; color: ink.bg; border.color: ink.border
            TextInput {
                id: link; objectName: "share-url"; x: 15; width: parent.width-30; anchors.verticalCenter: parent.verticalCenter
                text: webShare.link; color: ink.text; font.family: "Consolas"; font.pixelSize: 17
                readOnly: true; selectByMouse: true; selectedTextColor: ink.on; selectionColor: ink.accent; clip: true
            }
        }
        Txt { cy: 129; tone: ink.sub; text: share.manual?qsTr("Appuyez sur Ctrl + C pour copier le lien."):share.catbox?qsTr("Collez le lien dans Discord pour partager la vidéo."):qsTr("Le lien ouvre la vidéo dans le navigateur. Pensez à le copier.") }
        Txt { cy: 161; width: parent.width; text: share.retention; tone: ink.sub; px: 14 }
        Btn { x: 0; cy: parent.height-55; width: 147; text: qsTr("Fermer"); onClicked: share.dismiss() }
        Btn { objectName: "share-copy"; x: parent.width-width; cy: parent.height-55; height: 46; width: 220
              icon: share.copied?"check":"copy"; text: share.copied?qsTr("Lien copié"):qsTr("Copier le lien"); variant: 1; onClicked: share.copy() }
    }
}
