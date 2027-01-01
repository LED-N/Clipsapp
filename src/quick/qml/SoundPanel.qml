import QtQuick

DialogFrame {
    id: bank
    objectName: "sounds"
    property string eventName
    property string setting
    property string selected
    property int gain
    property bool classics: false
    readonly property var entries: prefs.soundBank(classics)
    property string playing: ""
    readonly property string currentName: entries.find(item=>item.id===selected)?.name||""
    panelWidth: 708; panelHeight: 812; drawer: true; titleY: 45
    title: qsTr("Sons de confirmation")
    Component.onCompleted: classics=!entries.find(item=>item.id===selected)
    function play(item) {
        playing=item.id
        prefs.listen(item.id,gain)
        silence.interval=item.duration
        silence.restart()
    }
    Timer { id: silence; onTriggered: bank.playing="" }
    Txt { x: 34; cy: 90; px: 17; weight: 600; tone: ink.accent; text: bank.eventName }
    Btn {
        objectName: "soundBank"
        x: parent.width-198; cy: 90; width: 172; height: 33; px: 14; variant: 3; caret: true
        text: bank.classics?qsTr("7 classiques"):qsTr("8 sons")
        tip: qsTr("Voir les sons d’origine et ceux de Panorama")
        onClicked: ui.menu(this,[{text:"Panorama",checked:!bank.classics},{text:qsTr("Classiques"),checked:bank.classics}],i=>bank.classics=i===1,179)
    }
    Hairline { x: 32; y: 122; width: parent.width-64 }
    Repeater {
        model: bank.entries
        delegate: Rectangle {
            id: row
            required property int index
            required property var modelData
            objectName: "soundRow-"+index
            readonly property bool chosen: modelData.id===bank.selected
            readonly property bool listening: modelData.id===bank.playing
            readonly property color pigment: chosen?ink.accent:ink.muted
            x: 20; y: 131+index*76; width: parent.width-40; height: 68; radius: 12
            color: chosen?ink.tint:selectRow.hover?ink.hover:"transparent"
            border.color: chosen?ink.mix(ink.bg,ink.accent,.45):"transparent"
            Behavior on color { ColorAnimation { duration: ink.ms(134) } }
            Hairline { x: 15; y: 72; width: parent.width-30
                visible: !row.chosen && row.index<bank.entries.length-1 && bank.entries[row.index+1]?.id!==bank.selected }
            Rectangle {
                x: 21; y: 24; width: 20; height: 20; radius: 10
                border.width: 1.5; border.color: row.chosen?ink.accent:ink.border
                color: row.chosen?ink.accent:ink.bg
                Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: ink.on
                    scale: row.chosen?1:0; Behavior on scale { NumberAnimation { duration: ink.ms(153); easing.type: Easing.OutCubic } } }
            }
            Txt { x: 59; cy: 24; width: 182; px: 17; weight: 600; tone: row.chosen?ink.accent:ink.text; text: row.modelData.name }
            Txt { x: 59; cy: 46; width: 184; px: 14; tone: ink.sub; text: row.modelData.subtitle }
            Canvas {
                id: wave
                x: 258; y: 16; width: 221; height: 36
                property color tone: row.pigment
                property var levels: row.modelData.peaks
                onToneChanged: requestPaint()
                onLevelsChanged: requestPaint()
                onPaint: {
                    const painter=getContext("2d")
                    painter.clearRect(0,0,width,height)
                    painter.fillStyle=tone
                    for (let i=0;i<levels.length;i++) {
                        const h=Math.max(1,levels[i]*17)
                        painter.fillRect(i*3,18-h,1.9,2*h)
                    }
                }
                Rectangle {
                    visible: row.listening && ink.animate
                    width: 2; height: 36; radius: 1; color: ink.text
                    NumberAnimation on x { running: row.listening && ink.animate; from: 0; to: wave.width-2; duration: row.modelData.duration }
                }
            }
            Txt { x: 491; cy: 34; width: 66; horizontalAlignment: Text.AlignRight; mono: true; px: 14; tone: ink.sub; text: row.modelData.duration+" ms" }
            Hit { id: selectRow; accessible: row.modelData.name; onClicked: bank.selected=row.modelData.id }
            Btn { x: parent.width-61; cy: 34; icon: row.listening?"wave":"play"; height: 40; glyphSize: 17
                variant: row.chosen?2:0; tip: qsTr("Écouter ")+row.modelData.name+"   ·   "+bank.gain+qsTr(" %"); onClicked: bank.play(row.modelData) }
        }
    }
    Btn { x: 29; cy: parent.height-54; width: 155; text: qsTr("Annuler"); variant: 3; onClicked: bank.dismiss() }
    Btn { objectName: "soundApply"; x: parent.width-243; cy: parent.height-54; width: 212; height: 45; text: qsTr("Utiliser ce son"); icon: "check"; variant: 1
        available: !!bank.currentName
        onClicked: { prefs.set(bank.setting,bank.selected); bank.finish() } }
}
