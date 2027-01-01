import QtQuick

DialogFrame {
    id: options
    readonly property var settings: studio.profile.video
    readonly property bool variable: settings.rateControl==="quality"
    panelWidth: 667; panelHeight: variable?657:550
    title: qsTr("Options vidéo avancées")
    subtitle: qsTr("Ces réglages s’appliquent aux prochaines captures de ce profil.")
    SetRow { cy: 164; inset: 32; label: qsTr("Codec vidéo") }
    Segment { x: parent.width-367; cy: 164; width: 335; labels: ["H.264","HEVC"]; current: options.settings.codec==="hevc"?1:0; onPicked: i=>prefs.set("codec",i?"hevc":"h264") }
    SetRow { cy: 224; inset: 32; label: qsTr("Effort d’encodage") }
    Segment { x: parent.width-367; cy: 224; width: 335; labels: [qsTr("Rapide"),qsTr("Approfondi")]; tips: [qsTr("Réduire le travail du GPU"),qsTr("Consacrer plus de temps à l’encodage")]; current: options.settings.effort==="fast"?0:1; onPicked: i=>prefs.set("effort",i?"thorough":"fast") }
    SetRow { cy: 284; inset: 32; label: qsTr("Régulation du débit") }
    Segment { x: parent.width-367; cy: 284; width: 335; labels: [qsTr("Débit cible"),qsTr("Qualité constante")]; current: options.variable?1:0; onPicked: i=>prefs.set("control",i?"quality":"bitrate") }
    SetRow { cy: 360; inset: 32; label: options.variable?qsTr("Débit maximal"):qsTr("Débit vidéo"); value: options.settings.bitrateMbps+" Mbit/s"; tone: ink.accent }
    SliderBar { x: 27; cy: 397; width: parent.width-54; low: 5; high: 300; value: options.settings.bitrateMbps; onMoved: v=>prefs.set("bitrate",v) }
    SetRow { visible: options.variable; cy: 461; inset: 32; label: qsTr("Niveau de qualité   ·   plus bas pour plus de détails"); value: options.settings.quality; tone: ink.accent }
    SliderBar { visible: options.variable; x: 27; cy: 498; width: parent.width-54; low: 10; high: 30; value: options.settings.quality; onMoved: v=>prefs.set("quality",v) }
    Txt { x: 32; cy: parent.height-52; width: parent.width-267; text: qsTr("Tampon estimé à ")+prefs.captureInfo.usage+qsTr(" Mio"); tone: prefs.captureInfo.over?ink.gold:ink.muted }
    Btn { x: parent.width-215; cy: parent.height-52; width: 183; text: qsTr("Terminer"); icon: "check"; variant: 1; onClicked: options.finish() }
}
