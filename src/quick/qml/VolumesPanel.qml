import QtQuick

DialogFrame {
    id: dialog
    property var cues
    title: qsTr("Volume des sons")
    subtitle: qsTr("Chaque confirmation a son propre volume.")
    panelWidth: 713; panelHeight: 516
    Repeater {
        model: [qsTr("Clip sauvegardé"),qsTr("Capture d’écran"),qsTr("Début d’enregistrement"),qsTr("Fin d’enregistrement")]
        delegate: Item {
            id: level
            required property string modelData
            required property int index
            readonly property var cue: dialog.cues[index]
            property int gain: cue[1]
            x: 32; y: 128+index*74; width: parent.width-64; height: 74
            Txt { cy: 37; weight: 600; text: level.modelData }
            SliderBar { x: 216; width: parent.width-368; cy: 37; value: level.gain; onMoved: v=>{level.gain=v; prefs.set(level.cue[3]+"Volume",v)} }
            Txt { x: parent.width-132; cy: 37; mono: true; tone: ink.accent; text: level.gain+qsTr(" %") }
            Btn { x: parent.width-42; cy: 37; icon: "play"; variant: 2; tip: qsTr("Écouter"); onClicked: prefs.listen(level.cue[0],level.gain) }
        }
    }
    Btn { x: parent.width-188; cy: parent.height-52; width: 156; text: qsTr("Terminer"); icon: "check"; variant: 1; onClicked: dialog.finish() }
}
