import QtQuick

DialogFrame {
    id: jobPanel
    objectName: "result-dialog"
    readonly property var report: work.activity
    readonly property bool local: work.mode==="local"
    readonly property bool protectedSource: !!media?.details.locked
    readonly property bool remove: local && success && !protectedSource && !!studio.options.removeAfterExport
    readonly property bool sharing: work.mode==="share"
    readonly property bool multiple: report.count>1
    readonly property bool live: work.running
    readonly property bool success: !live && !!report.ok
    readonly property var file: report.current||{}
    readonly property real f: surface.height/746
    readonly property var media: file.source?clips.item(file.source):null
    drawer: false
    panelWidth: sharing?703:654
    panelHeight: live?362:sharing && (multiple || success)?746:392
    title: live?(sharing?qsTr("Préparation pour Discord"):qsTr("Export en cours")):report.cancelled?qsTr("Opération annulée"):
           report.failed?(success?qsTr("Résultats à vérifier"):qsTr("Traitement interrompu")):sharing?(multiple?qsTr("Copies prêtes à partager"):qsTr("Copie prête à partager")):qsTr("Export terminé")
    Behavior on panelHeight { NumberAnimation { duration: ink.ms(278); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
    function closeResult() {
        const erase=remove
        jobPanel.finish()
        if (erase) work.removeOriginal()
        if (!work.running) work.finish()
    }
    onRejected: if (!live) work.finish()
    Hairline { x: 34; y: jobPanel.live || !jobPanel.sharing?93:108*jobPanel.f; width: parent.width-68 }
    Item {
        visible: jobPanel.live
        anchors.fill: parent
        Txt { x: 34; cy: 129; width: parent.width-185; px: 18; weight: 600; text: jobPanel.file.name||"" }
        Txt { x: parent.width-width-35; cy: 129; mono: true; px: 23; weight: 600; tone: ink.accent; text: jobPanel.report.percent+qsTr(" %") }
        Rectangle {
            x: 34; y: 166; height: 9; width: parent.width-68; radius: 5; color: ink.line
            Rectangle {
                height: 9; width: Math.max(7,parent.width*jobPanel.report.percent/100); radius: 5; color: ink.accent
                Behavior on width { NumberAnimation { duration: ink.ms(194); easing.type: Easing.OutCubic } }
            }
        }
        Txt { x: 34; cy: 208; width: parent.width-65; tone: ink.sub; text: jobPanel.report.stage||qsTr("Préparation…") }
        Txt { x: 34; cy: 244; tone: ink.muted; text: (jobPanel.multiple?(Math.max(1,jobPanel.report.index+1)+" / "+jobPanel.report.count+"   ·   "):"")+
              (jobPanel.report.eta>0?qsTr("Encore %1").arg(ink.duration(jobPanel.report.eta*1000)):qsTr("L’original est conservé.")) }
        Btn { x: 34; cy: 305; text: jobPanel.report.stopping?qsTr("Annulation…"):qsTr("Annuler"); variant: 4; width: 164; available: !jobPanel.report.stopping; onClicked: work.cancel() }
        Btn { x: parent.width-236; cy: 305; text: qsTr("En arrière-plan"); icon: "minimize"; width: 202; onClicked: jobPanel.finish() }
    }
    Item {
        anchors.fill: parent
        visible: !jobPanel.live && jobPanel.sharing && (jobPanel.success || jobPanel.multiple)
        opacity: visible?1:0
        Behavior on opacity { NumberAnimation { duration: ink.ms(267); easing.type: Easing.OutCubic } }
        Item {
            visible: !jobPanel.multiple; anchors.fill: parent
            Preview {
                id: cover; objectName: "copyThumbnail"
                x: 34; y: 143*jobPanel.f; height: 332*jobPanel.f; width: parent.width-68; radius: 13; media: jobPanel.media
                scale: visible && jobPanel.success?1:1-ink.travel(.052)
                Behavior on scale { NumberAnimation { duration: ink.ms(362); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.spring } }
                MouseArea {
                    anchors.fill: parent; hoverEnabled: true; cursorShape: pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                    onEntered: ui.unhint()
                    property point start
                    property bool fired
                    onPressed: mouse=>{ start=Qt.point(mouse.x,mouse.y); fired=false }
                    onPositionChanged: mouse=>{ if (pressed && !fired && Math.hypot(start.x-mouse.x,start.y-mouse.y)>7) { fired=true; work.copy(0,true) } }
                }
            }
            Txt { x: 34; cy: 526*jobPanel.f; px: 21; weight: 600; width: parent.width-68; text: (jobPanel.file.target||"").split(/[\\/]/).pop()||"" }
            Txt {
                x: 34; cy: 567*jobPanel.f; tone: ink.sub
                readonly property real length: jobPanel.file.duration||0
                readonly property string time: !length?"":length>=60000?ink.duration(length):
                    (Math.round(length/100)/10).toString().replace(".",i18n.english?".":",")+((i18n.english?Math.round(length/100)===10:length<2000)?qsTr(" seconde"):qsTr(" secondes"))
                text: [time,jobPanel.file.codec,ink.bytes(jobPanel.file.size||0)].filter(a=>a).join("    ·    ")
                Hit { tip: (jobPanel.file.detail||"").replace(" FPS",qsTr(" i/s")); cursorShape: Qt.ArrowCursor; keyboard: false }
            }
        }
        ListView {
            id: files
            x: 27; y: 128*jobPanel.f; height: 460*jobPanel.f; width: parent.width-54; visible: jobPanel.multiple
            clip: true; boundsBehavior: Flickable.StopAtBounds; model: visible?work:null
            delegate: Item {
                required property var job
                required property int index
                width: files.width; height: 84
                Preview { x: 7; y: 14; width: 96; height: 54; radius: 8; media: clips.item(parent.job.source) }
                Txt { x: 124; cy: 31; width: parent.width-245; text: parent.job.name; px: 16; weight: 600 }
                Txt { x: 124; cy: 55; width: parent.width-252; tone: parent.job.failed?ink.red:ink.sub; px: 14; text: parent.job.ok?ink.bytes(parent.job.size):parent.job.detail||parent.job.state
                      Hit { tip: parent.truncated?parent.text:""; cursorShape: Qt.ArrowCursor; keyboard: false } }
                Btn { x: parent.width-97; cy: 42; icon: parent.job.failed?"refresh":"copy"; available: parent.job.failed || parent.job.ok; tip: parent.job.failed?qsTr("Réessayer"):qsTr("Copier"); onClicked: parent.job.failed?work.retry(parent.index):work.copy(parent.index) }
                Btn { x: parent.width-50; cy: 42; icon: "open"; available: parent.job.ok; tip: qsTr("Voir dans le dossier"); variant: 3; onClicked: work.openOutput(parent.index) }
                Hairline { x: 8; width: parent.width-16; y: 83 }
            }
        }
        ScrollThumb { view: files }
        Txt { x: 34; cy: 626*jobPanel.f; tone: ink.sub; text: jobPanel.multiple?qsTr("Les copies seront retirées à la fermeture de ce panneau."):qsTr("La copie temporaire sera retirée à la fermeture de ce panneau.") }
        Btn {
            id: send
            x: 34; cy: 686*jobPanel.f; width: 366; height: 52; text: qsTr("Glisser dans Discord"); icon: "grip"; variant: 1; available: jobPanel.success
            tip: ink.tip(qsTr("Glisser dans Discord"),"grip","",qsTr("Maintenez le clic et déposez le fichier dans la conversation de votre choix."))
            onClicked: studio.notice(qsTr("Glisser-déposer"),qsTr("Maintenez le clic et déplacez la souris vers Discord."),"grip")
            MouseArea {
                anchors.fill: parent; enabled: send.available; cursorShape: pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                property point origin
                property bool dragged: false
                hoverEnabled: true
                onContainsMouseChanged: if (containsMouse) ui.hint(send,send.tip); else ui.unhint(send)
                onPressed: mouse=>{ origin=Qt.point(mouse.x,mouse.y); dragged=false; ui.unhint(send) }
                onPositionChanged: mouse=>{ if (pressed && !dragged && Math.hypot(mouse.x-origin.x,mouse.y-origin.y)>7) { dragged=true; work.copy(-1,true) } }
                onClicked: if (!dragged) send.clicked()
            }
        }
        Btn { x: 415; cy: 686*jobPanel.f; width: parent.width-x-34; height: 52; text: jobPanel.multiple?qsTr("Tout copier"):qsTr("Copier le fichier"); icon: "copy"; available: jobPanel.success; onClicked: work.copy() }
    }
    Item {
        anchors.fill: parent; visible: !jobPanel.live && (!jobPanel.sharing || (!jobPanel.success && !jobPanel.multiple))
        Rectangle {
            x: 35; y: 127; width: 60; height: 60; radius: 30; color: ink.mix(ink.bg,jobPanel.success?ink.accent:ink.red,.12)
            scale: jobPanel.live?1-ink.travel(.6):1
            Behavior on scale { NumberAnimation { duration: ink.ms(356); easing.type: Easing.OutBack } }
            Glyph { anchors.centerIn: parent; name: jobPanel.success?"check":jobPanel.report.cancelled?"x":"warn"; tone: jobPanel.success?ink.accent:ink.red; d: 28 }
        }
        Txt { x: 114; cy: 140; width: parent.width-155; px: 18; weight: 650; text: jobPanel.file.name||"Export" }
        Txt { x: 114; cy: 172; tone: ink.sub; text: jobPanel.success?ink.bytes(jobPanel.file.size)+(jobPanel.remove?qsTr("    ·    Suppression à confirmer"):qsTr("    ·    Original conservé")):qsTr("Le fichier d’origine est intact.") }
        Txt {
            x: 35; y: 217; width: parent.width-70; text: jobPanel.report.cancelled?qsTr("Opération annulée."):jobPanel.file.detail||""; tone: ink.sub
            wrapMode: Text.Wrap; maximumLineCount: 4
            Hit { tip: parent.truncated?parent.text:""; cursorShape: Qt.ArrowCursor; keyboard: false }
        }
        Item {
            visible: jobPanel.local && jobPanel.success
            x: 35; y: 249; width: parent.width-70; height: 54
            CheckBoxMark { cx: 9; cy: 14; checked: jobPanel.remove }
            Txt { x: 30; cy: 14; weight: 600; text: jobPanel.protectedSource?qsTr("Original protégé"):qsTr("Supprimer l’original"); tone: jobPanel.protectedSource?ink.muted:ink.text }
            Txt { x: 30; cy: 39; px: 13; tone: ink.sub; text: jobPanel.protectedSource?qsTr("Retirez sa protection dans la bibliothèque pour le supprimer."):
                  jobPanel.remove?(ui.permanentDelete?qsTr("« Supprimer » lance le délai d’annulation de 5 secondes."):qsTr("« Corbeille » déplace l’original dans la corbeille.")):qsTr("Ce choix sera mémorisé pour les prochains exports.") }
            Hit { objectName: "removeOriginal"; enabled: !jobPanel.protectedSource; accessible: qsTr("Supprimer l’original")
                  onClicked: work.preferRemoval(!jobPanel.remove) }
        }
        Btn { objectName: "finishExport"; x: 33; cy: 339; text: jobPanel.remove?ui.deleteLabel:qsTr("Fermer"); variant: jobPanel.remove?4:0; width: 154; onClicked: jobPanel.closeResult() }
        Btn { x: parent.width-415; cy: 339; width: 145; visible: jobPanel.success; text: qsTr("Copier"); icon: "copy"; variant: 3; onClicked: work.copy() }
        Btn { x: parent.width-259; cy: 339; width: 225; visible: jobPanel.success; text: qsTr("Ouvrir"); icon: "open"; variant: 1; onClicked: { jobPanel.finish(); work.openOutput(); work.finish() } }
        Btn { x: parent.width-259; cy: 339; width: 225; visible: jobPanel.sharing && jobPanel.file.failed===true; text: qsTr("Réessayer"); icon: "refresh"; variant: 1; onClicked: work.retry(0) }
    }
}
