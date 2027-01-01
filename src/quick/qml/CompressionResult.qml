import QtQuick

Item {
    id: screen
    readonly property bool emptyResult: !live && !report.ok
    objectName: "compression-result"
    readonly property var report: work.activity
    readonly property bool live: work.running
    readonly property color tone: report.failed || report.cancelled ? ink.gold:emptyResult?ink.sub:ink.accent
    property int old: -1
    property real gain: 1
    onLiveChanged: {
        if (!live && ink.travel(1) && studio.visible) tally.restart()
        else { tally.stop(); gain=1 }
    }
    SequentialAnimation {
        id: tally
        PropertyAction { target: screen; property: "gain"; value: 0 }
        PauseAnimation { duration: 240 }
        NumberAnimation { target: screen; property: "gain"; from: 0; to: 1; duration: 795; easing.type: Easing.OutCubic }
    }
    function back() {
        if (live) ui.go(0)
        else work.finish()
    }
    function finish() { work.finish(); ui.go(0) }
    Btn { x: 30; cy: 75; icon: "chevleft"; tip: live?qsTr("Laisser tourner en arrière-plan"):qsTr("Retour au compresseur"); onClicked: screen.back() }
    Txt { x: 91; cy: 75; px: 34; weight: 700; text: screen.live?qsTr("Compression en cours"):screen.report.cancelled?qsTr("Compression interrompue"):qsTr("Compression terminée") }
    Panel {
        id: banner
        x: 30; y: 151; width: screen.width-70; height: 160; radius: 21
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: ink.mix(ink.bg,screen.tone,.095) }
            GradientStop { position: 1; color: ink.soft }
        }
        Rectangle {
            x: 33; y: 45; width: 70; height: 70; radius: 35; color: ink.alpha(ink.bg,.30)
            Glyph { anchors.centerIn: parent; name: screen.live?"minimize":screen.report.cancelled?"x":screen.report.failed?"warn":screen.emptyResult?"info":"check"; tone: screen.tone; d: 30 }
            scale: screen.live?.88:1
            Behavior on scale { NumberAnimation { duration: ink.ms(480); easing.type: Easing.BezierSpline; easing.bezierCurve: [.18,1.8,.26,1,1,1] } }
        }
        Txt { objectName: "compressionSummary"; x: 132; cy: 56; width: parent.width*.53-145; px: 25; weight: 700
              text: screen.live?(screen.report.current.name||qsTr("Préparation")):screen.report.ok?screen.report.ok+(screen.report.ok>1?qsTr(" clips compressés"):qsTr(" clip compressé")):
                    screen.report.cancelled?qsTr("Compression annulée"):screen.report.failed?qsTr("Échec de la compression"):qsTr("Originaux conservés") }
        Txt { x: 132; cy: 103; width: parent.width*.53-145; tone: ink.sub; px: 16
              text: screen.live?screen.report.stage:screen.emptyResult?
                    (!screen.report.failed && !screen.report.cancelled && screen.report.skipped?qsTr("Aucun clip ne nécessite de nouvelle copie."):qsTr("Aucun fichier remplacé.")):screen.report.copies?qsTr("Les copies sont rangées à côté des originaux."):
                  screen.report.permanent?qsTr("Les originaux remplacés ont été supprimés."):qsTr("Les originaux remplacés sont dans la corbeille.") }
        Hairline { x: parent.width*.546; y: 39; height: 82 }
        Txt { x: parent.width*.602; cy: 54; text: screen.live?qsTr("Progression"):screen.report.copies?qsTr("Taille des copies"):qsTr("Taille finale"); tone: ink.sub; weight: 600 }
        Txt { x: parent.width*.602; cy: 103; text: screen.live?screen.report.percent+qsTr(" %"):screen.emptyResult?"—":ink.bytes(screen.report.size); weight: 700; px: 29 }
        Txt { x: parent.width*.808; cy: 54; text: screen.live?qsTr("Fichier en cours"):screen.report.copies?qsTr("Réduction"):qsTr("Espace libéré"); tone: ink.sub; weight: 600 }
        Txt { x: parent.width*.808; cy: 103; text: screen.live?(screen.report.index+1)+" / "+screen.report.count:screen.report.saved?"−"+ink.bytes(screen.report.saved*screen.gain):"—"; weight: 700; px: 29; tone: screen.tone }
        Rectangle {
            x: 29; y: parent.height-16; width: (parent.width-58)*(screen.live?screen.report.percent/100:1); height: 4; color: ink.accent; radius: 2; opacity: screen.live?1:0
            Behavior on width { NumberAnimation { duration: ink.ms(240); easing.type: Easing.OutCubic } }
            Behavior on opacity { NumberAnimation { duration: ink.ms(390) } }
        }
    }
    Item {
        x: 57; y: 346; width: parent.width-127; height: parent.height-y-122
        Txt { cy: 16; text: "Clip"; small: true }
        Txt { x: parent.width*.458; cy: 16; text: "Format"; small: true }
        Txt { x: parent.width*.62; cy: 16; text: screen.live?qsTr("Progression"):qsTr("Taille finale"); small: true }
        Txt { x: parent.width*.847; cy: 16; text: screen.live?qsTr("État"):"Original"; small: true }
        ListView {
            id: list
            y: 44; width: parent.width; height: parent.height-y; model: work; clip: true; boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            delegate: Item {
                id: row
                required property var job
                required property int index
                width: list.width; height: 61
                readonly property bool active: screen.live && screen.report.index===index
                readonly property color tint: job.failed?ink.red:job.ok||active?ink.accent:ink.sub
                Rectangle { anchors.fill: parent; radius: 8; color: row.active?ink.tint:tap.hover?ink.pan:"transparent"; Behavior on color { ColorAnimation { duration: ink.ms(162) } } }
                Preview { y: 10; width: 74; height: 41; media: clips.item(row.job.source)||clips.item(row.job.target); radius: 7 }
                Txt { x: 101; cy: 30; width: parent.width*.44-x; px: 15; weight: 600; text: row.job.name }
                Txt { x: parent.width*.458; cy: 30; text: row.job.ok && row.job.codec?row.job.codec:"—"; tone: ink.sub }
                Txt { x: parent.width*.62; cy: 30; text: screen.live?row.job.progress+qsTr(" %"):row.job.ok?ink.bytes(row.job.size):row.job.skipped?ink.bytes(row.job.before):row.job.state; mono: row.job.ok; tone: row.job.failed?ink.red:ink.text }
                Txt { x: parent.width*.847; cy: 30; text: screen.live?row.job.state:row.job.replaced?qsTr("Remplacé"):qsTr("Conservé", "result"); tone: row.tint; weight: 600 }
                Hairline { y: 60; width: parent.width }
                Hit { id: tap; cursorShape: row.job.ok?Qt.PointingHandCursor:Qt.ArrowCursor
                      tip: row.job.detail|| (row.job.ok?ink.tip(qsTr("Voir le fichier"),"open","",row.job.target):row.job.state)
                      onClicked: if (row.job.ok) studio.reveal(row.job.target) }
            }
        }
        ScrollThumb { view: list }
    }
    Txt {
        x: 49; cy: parent.height-64; width: parent.width-777; tone: ink.muted
        text: screen.live?screen.report.eta>0?qsTr("Encore %1 environ pour ce clip.").arg(ink.duration(screen.report.eta*1000)):qsTr("Vous pouvez revenir à la bibliothèque pendant le traitement."):
              screen.report.skipped || screen.report.failed?[screen.report.skipped?screen.report.skipped+(screen.report.skipped>1?qsTr(" ignorés"):qsTr(" ignoré")):"",screen.report.failed?screen.report.failed+(screen.report.failed>1?qsTr(" échecs"):qsTr(" échec")):"",qsTr("Survolez une ligne pour le détail.")].filter(s=>s).join("    ·    "):
              screen.report.copies?qsTr("La réduction compare les fichiers. Les copies occupent de l’espace supplémentaire."):qsTr("Les fichiers ont été vérifiés avant le remplacement.")
    }
    Btn { objectName: "compressionStop"; x: parent.width-603; cy: parent.height-64; width: 218; variant: screen.live?4:3; text: screen.live?qsTr("Annuler"):qsTr("Autre sélection"); available: !screen.report.stopping; onClicked: screen.live?work.cancel():screen.back() }
    Btn { x: parent.width-339; cy: parent.height-64; width: 290; height: 45; icon: "clips"; text: qsTr("Retour à la bibliothèque"); variant: 1; onClicked: screen.live?ui.go(0):screen.finish() }
}
