import QtQuick

DialogFrame {
    id: result
    objectName: "storage-done"
    readonly property var report: work.activity
    panelWidth: 608
    panelHeight: 318
    title: report.cancelled ? qsTr("Compression interrompue") :
           report.failed ? qsTr("Compression à vérifier") : qsTr("Compression terminée")
    function details() {
        result.finish()
        ui.go(5)
    }
    Hairline { x: 32; y: 87; width: parent.width-64 }
    Glyph { cx: 51; cy: 131; name: result.report.failed?"warn":result.report.cancelled?"x":"check"; tone: result.report.failed?ink.gold:ink.accent; d: 28 }
    Txt { x: 83; cy: 131; width: parent.width-113; weight: 650; px: 19
          text: result.report.ok===1 ? qsTr("1 clip compressé") : qsTr("%1 clips compressés").arg(result.report.ok) }
    Txt { x: 34; cy: 184; width: parent.width-68; wrapMode: Text.Wrap; tone: ink.sub
          text: [result.report.ok ? qsTr("Taille finale %1").arg(ink.bytes(result.report.size)) : qsTr("Aucun fichier remplacé."),
                 result.report.skipped ? qsTr("Ignorés %1").arg(result.report.skipped) : "",
                 result.report.failed ? qsTr("Échecs %1").arg(result.report.failed) : ""].filter(s=>s).join("    ·    ") }
    Btn { x: 32; cy: 261; width: 140; text: qsTr("Fermer"); onClicked: result.dismiss() }
    Btn { objectName: "storage-details"; x: parent.width-width-32; cy: 261; width: 214; text: qsTr("Voir les résultats"); icon: "compress"; variant: 1; onClicked: result.details() }
}
