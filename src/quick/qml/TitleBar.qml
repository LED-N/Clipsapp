import QtQuick

Rectangle {
    id: bar
    height: 72
    property alias searchBox: input
    readonly property real replayAnchor: replayButton.x+80
    readonly property real recordAnchor: recordButton.x+recordButton.width/2
    property var shelf: ui.page===2?shots:clips
    function focusSearch() {
        if (!ui.inLibrary) ui.go(0)
        if (!ui.inLibrary || ui.modal) return
        input.forceActiveFocus()
        input.selectAll()
    }
    gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0; color: ink.mix(ink.bg,ink.accent,.065) }
        GradientStop { position: .5; color: ink.mix(ink.bg,ink.text,.015) }
        GradientStop { position: 1; color: ink.bg }
    }
    Hairline { y: 71; width: parent.width }
    MouseArea {
        anchors.fill: parent
        onPressed: studio.windowAction("move")
        onDoubleClicked: studio.windowAction("max")
    }
    Txt { x: 24; cy: 35; px: 22; weight: 700; text: "Clipsapp" }
    Rectangle {
        id: field
        x: 171; y: 16; height: 40; width: Math.min(535,replayButton.x-205); radius: 12
        color: ink.soft
        border.color: input.activeFocus?ink.mix(ink.bg,ink.accent,.69):ink.line
        Glyph { cx: 21; cy: 20; name: "search"; tone: ink.sub; d: 17 }
        Txt { x: 41; cy: 20; visible: !input.text; tone: ink.sub; width: parent.width-112
              text: ui.page===0 && clips.summary.total?qsTr("Rechercher un clip, un jeu ou un signet…"):qsTr("Rechercher dans la bibliothèque…") }
        Hit { keyboard: false; cursorShape: Qt.IBeamCursor; onClicked: bar.focusSearch() }
        TextInput {
            id: input
            objectName: "search"
            x: 41; width: parent.width-104; height: parent.height
            font.family: "Segoe UI"; font.pixelSize: 15
            clip: true; color: ink.text; selectedTextColor: ink.on; selectionColor: ink.accent
            verticalAlignment: TextInput.AlignVCenter
            selectByMouse: true
            activeFocusOnTab: true
            text: (ui.page===0 || ui.page===2) ? bar.shelf.query : ""
            onActiveFocusChanged: if (activeFocus && !ui.inLibrary && !ui.modal) bar.focusSearch()
            onTextEdited: if (ui.inLibrary && !ui.modal) bar.shelf.query=text
            Keys.onEscapePressed: { bar.shelf.query=""; ui.forceActiveFocus() }
            onAccepted: {
                if (bar.shelf.count===1) bar.shelf.select(bar.shelf.at(0).path)
                ui.forceActiveFocus()
            }
        }
        Rectangle {
            visible: !input.text; x: field.width-61; y: 9; width: 49; height: 22; radius: 6
            color: ink.pan; border.color: ink.line
            Txt { anchors.centerIn: parent; text: "Ctrl F"; px: 12; weight: 600; tone: ink.sub }
        }
        Btn { visible: !!input.text; x: field.width-38; cy: 20; height: 32; icon: "x"; variant: 3; tip:qsTr("Effacer la recherche"); onClicked: bar.shelf.query="" }
    }
    CaptureButton { id: replayButton; x: bar.width-652; y: 9; replay: true }
    Hairline { x: bar.width-417; y: 18; height: 36 }
    CaptureButton { id: recordButton; x: bar.width-395; y: 9; replay: false }
    Repeater {
        model: [qsTr("Réduire"),studio.visibility===Window.Maximized?qsTr("Restaurer"):qsTr("Agrandir"),qsTr("Fermer")]
        delegate: Item {
            id: systemButton
            required property int index
            required property string modelData
            width: 43; height: 64; y: 4; x: bar.width-129+43*index
            Rectangle {
                anchors.centerIn: parent; radius: 9; width: 37; height: 37
                color: systemButton.index===2 ? ink.red : ink.text
                opacity: tap.pressed?.25:tap.hover?.105:0
                Behavior on opacity { NumberAnimation { duration: ink.ms(115) } }
            }
            Rectangle {
                visible: systemButton.index===1
                anchors.centerIn: parent; width: 10; height: 10; radius: 1
                color: "transparent"; border.color: ink.sub
            }
            Rectangle { visible: systemButton.index!==1; anchors.centerIn: parent; width: systemButton.index===2?14:11; height: 1.3; color: ink.sub; rotation: systemButton.index===2?45:0 }
            Rectangle { visible: systemButton.index===2; anchors.centerIn: parent; width: 14; height: 1.3; color: ink.sub; rotation: -45 }
            Hit { id: tap; keyboard: false; tip: systemButton.modelData; onClicked: studio.windowAction(["min","max","close"][systemButton.index]) }
        }
    }
}
