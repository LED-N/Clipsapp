import QtQuick
import QtQuick.Shapes

Item {
    id: diagnostic
    readonly property var measures: studio.performance
    readonly property var samples: measures.samples||[]
    readonly property bool valid: !!measures.valid
    property var memory: ({})
    function mib(value) {
        if (!value && value!==0) return "—"
        return (value<10485760?(value/1048576).toFixed(1):Math.round(value/1048576).toString()).replace(".",i18n.english?".":",")+qsTr(" Mio")
    }
    readonly property string memoryLabel: memory.resident?qsTr("RAM privée"):qsTr("RAM totale")
    readonly property string bufferLabel: memory.disk?qsTr("Replay sur disque"):qsTr("Tampon du replay")
    // This component is unloaded when leaving diagnostics. No background
    // sampling, and never an idle redraw when the page is hidden.
    Timer {
        objectName: "diagnosticMemoryTimer"
        running: diagnostic.visible && studio.visible && studio.visibility!==Window.Minimized && ui.page===20
        interval: 2000; triggeredOnStart: true; repeat: true
        onTriggered: diagnostic.memory=studio.memoryUsage()
    }
    readonly property var stats: [
        [valid?measures.fps+qsTr(" i/s"):"—",studio.profile.video.fps+qsTr(" i/s demandées")],
        [valid?measures.lost.toFixed(1).replace(".",i18n.english?".":",")+qsTr(" %"):"—",qsTr("Dernière minute")],
        [valid?measures.delay.toFixed(1).replace(".",i18n.english?".":",")+" ms":"—",qsTr("95ᵉ percentile")],
        [mib(memory.resident||memory.total),memory.active?(bufferLabel+" · "+mib(memory.buffer)):qsTr("Replay arrêté")]]
    function line(channel) {
        const area=chart.width-116
        return samples.map(p=>Qt.point(76+p.time*area,284-p[channel]*180/Math.max(1,measures.ceiling||16)))
    }
    Item {
        x: 30; y: 0; width: parent.width-69; height: parent.height
        Btn { x: 0; cy: 73; icon: "back"; tip: ink.tip(qsTr("Retour aux réglages"),"back",qsTr("Échap")); onClicked: ui.go(6,ui.detail) }
        Txt { x: 60; cy: 73; text: qsTr("Diagnostic"); px: 34; weight: 700 }
        Badge { x: 327; cy: 77; text: studio.capture.busy?qsTr("En direct"):diagnostic.valid?qsTr("Dernière capture"):qsTr("Au repos") }
        Btn { x: parent.width-253; cy: 73; width: 250; icon: "copy"; text: studio.diagnosing?qsTr("Mesure en cours…"):qsTr("Copier le diagnostic")
            tip: ink.tip(qsTr("Copier le diagnostic"),"copy","",qsTr("Mesure la charge du PC pendant une seconde et copie le rapport dans le presse-papiers."))
            available: !studio.diagnosing; onClicked: studio.copyDiagnostic() }
        Repeater {
            model: [qsTr("Cadence de capture"),qsTr("Images perdues"),qsTr("Délai de traitement"),diagnostic.memoryLabel]
            delegate: Panel {
                id: card
                required property int index
                required property string modelData
                x: index*(width+21); y: 130; width: (parent.width-63)/4; height: 167
                Txt { x: 24; cy: 37; px: 16; text: card.modelData; tone: ink.sub }
                Txt { x: 24; cy: 87; px: 31; weight: 700; text: diagnostic.stats[card.index][0] }
                Txt { x: 24; cy: 134; px: 14; tone: ink.muted; text: diagnostic.stats[card.index][1] }
                Glyph { visible: card.index===3; cx: parent.width-29; cy: 37; d: 17; name: "info"; tone: ink.muted }
                Hit {
                    visible: card.index===3; objectName: visible?"diagnostic-memory":""
                    keyboard: false; cursorShape: Qt.ArrowCursor; Accessible.role: Accessible.StaticText
                    tip: ink.tip(qsTr("Mémoire de l’application"),"info","","",[
                        [qsTr("RAM privée"),diagnostic.memory.resident?diagnostic.mib(diagnostic.memory.resident)+qsTr(" de RAM propre à l’application."):qsTr("Indisponible sur cette version de Windows.")],
                        [qsTr("RAM totale"),diagnostic.mib(diagnostic.memory.total)+qsTr(" en comptant les pages partagées.")],
                        [qsTr("Mémoire engagée"),diagnostic.mib(diagnostic.memory.commit)+qsTr(" de mémoire privée engagée.")],
                        [diagnostic.bufferLabel,diagnostic.memory.active?diagnostic.mib(diagnostic.memory.buffer)+qsTr(" de données encodées."):qsTr("Aucun replay en cours.")]
                    ])
                }
            }
        }
        Panel {
            id: chart
            y: 323; width: parent.width; height: 344
            Txt { x: 22; cy: 37; px: 21; weight: 700; text: qsTr("Temps par image") }
            Badge { x: parent.width-243; cy: 39; text: qsTr("Capture", "recording"); tone: ink.live }
            Badge { x: parent.width-132; cy: 39; text: qsTr("Encodage"); tone: ink.style===0?ink.track(1):ink.accent }
            Repeater {
                model: 5
                delegate: Item {
                    required property int index
                    y: 104+45*index; width: chart.width; height: 1
                    Txt { x: 57-width; cy: 0; tone: ink.sub; mono: true; px: 13; text: ((diagnostic.measures.ceiling||16)*(4-parent.index)/4)+" ms" }
                    Hairline { x: 76; width: chart.width-116 }
                }
            }
            Shape {
                anchors.fill: parent
                visible: diagnostic.valid
                ShapePath { strokeColor: ink.live; strokeWidth: 2; fillColor: "transparent"
                    PathPolyline { path: diagnostic.line("read") } }
                ShapePath { strokeColor: ink.style===0?ink.track(1):ink.accent; strokeWidth: 2; fillColor: "transparent"
                    PathPolyline { path: diagnostic.line("encode") } }
            }
            Txt { small: true; x: 76; cy: 315; text: qsTr("Il y a 60 s") }
            Txt { small: true; x: parent.width-34-width; cy: 315; text: qsTr("Maintenant") }
            Badge { x: (parent.width-width)/2; cy: 171; height: 40; tone: ink.sub; px: 15; visible: !diagnostic.valid
                text: studio.capture.busy?qsTr("Collecte des premières images…"):qsTr("Le graphique se remplit pendant le replay ou l’enregistrement.") }
        }
        Txt { x: 0; cy: 725; px: 23; weight: 700; text: qsTr("Historique local") }
        Txt { x: 0; cy: 772; px: 16; tone: ink.sub; text: qsTr("Consultez les mesures du replay et de l’enregistrement sur ce PC.") }
        Btn { x: parent.width-300; cy: 749; width: 300; variant: 1; icon: "save"; text: qsTr("Exporter les mesures"); available: !!diagnostic.measures.history
            tip: qsTr("Enregistrer l’historique dans Téléchargements"); onClicked: studio.exportMeasures() }
        Txt { x: 0; cy: 850; width: parent.width; px: 15; text: studio.capture.warning||""; tone: ink.gold }
    }
}
