import QtQuick

Choice {
    property bool compact: false
    current: ui.audioExportFormat
    onPicked: i=>ui.audioExportFormat=i
    readonly property var formats: ["M4A", "MP3", "WAV"]
    options: [
        { text: "M4A   ·   AAC 256 kbit/s", tip: qsTr("Le format d’origine de Clipsapp, avec un fichier léger.") },
        { text: "MP3   ·   320 kbit/s", tip: qsTr("Pour partager le son avec la plupart des lecteurs.") },
        { text: qsTr("WAV   ·   PCM 16 bits"), tip: qsTr("Son non compressé pour le montage, environ 11,5 Mo par minute.") }
    ]
    text: compact ? formats[current] : options[current].text
    menuWidth: Math.max(256,width)
    tip: ink.tip(qsTr("Format audio"),"", "", options[current].tip)
}
