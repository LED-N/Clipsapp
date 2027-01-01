import QtQuick

Item {
    id: tile
    required property int index
    property var theme: prefs.themes[index]
    readonly property color backdrop: theme.background
    readonly property color accent: theme.accent
    readonly property color tint: ink.mix(backdrop,accent,.085)
    readonly property bool chosen: theme.selected
    height: 124
    scale: tap.pressed?1-ink.travel(.035):tap.hover?1+ink.travel(.012):1
    Behavior on scale { NumberAnimation { duration: ink.ms(172); easing.type: Easing.OutCubic } }
    RoundedImage { anchors.fill: parent; source: ink.land(tile.theme); sourceSize: Qt.size(380,251); radius: 14 }
    Rectangle {
        x: 16; y: 16; width: parent.width-32; height: 68; radius: 9
        color: tile.tint; border.color: ink.alpha(tile.accent,.29)
        Rectangle { x: 8; y: 8; width: 15; height: 51; radius: 5; color: tile.backdrop
            Rectangle { x: 3; y: 6; width: 9; height: 9; radius: 3; color: tile.accent } }
        Rectangle { x: 32; y: 12; width: 44; height: 4; radius: 2; color: ink.mix(tile.theme.text,tile.backdrop,.2) }
        Rectangle { x: 32; y: 23; width: parent.width-42; height: 3; radius: 1.5; color: ink.alpha(tile.accent,.34) }
        Repeater {
            model: 3
            delegate: Rectangle {
                required property int index
                x: 32+index*(width+4); y: 34; width: (parent.width-40)/3-4; height: 17; radius: tile.index===1?6:3
                color: index===0?tile.accent:ink.mix(tile.tint,tile.accent,index===1?.26:.15)
            }
        }
    }
    Rectangle {
        x: 0; y: 83; width: parent.width; height: 41; radius: 14; topLeftRadius: 0; topRightRadius: 0
        color: tile.chosen?ink.mix(ink.soft,tile.accent,.135):ink.pan
        Txt { x: 14; cy: 20; px: 16; weight: 650; tone: tile.chosen?tile.accent:ink.text; text: tile.theme.name }
        Rectangle {
            x: parent.width-32.5; y: 10.5; width: 19; height: 19; radius: 10
            color: tile.chosen?tile.accent:ink.soft; border.width: 1.3; border.color: tile.chosen?tile.accent:ink.border
            Glyph { d: 13; tone: "#111627"; name: "check"; cx: 9.5; cy: 9.5; visible: tile.chosen }
        }
    }
    Rectangle {
        anchors.fill: parent; radius: 14; color: "transparent"
        border.width: tile.chosen?1.9:1; border.color: tile.chosen || tap.hover?tile.accent:ink.border
    }
    Connections {
        target: ui
        function onNumberKey(digit) {
            if (digit===tile.index+1 && !tile.chosen) ui.changeTheme(tile,tile.index)
        }
    }
    Shortcut {
        sequence: String(tile.index+1)
        enabled: !ui.typing && !ui.modal && !ui.menuOpen && !tile.chosen
        onActivated: ui.changeTheme(tile,tile.index)
    }
    Hit {
        id: tap
        accessible: tile.theme.name
        tip: ink.tip(tile.theme.name,"palette",String(tile.index+1),[qsTr("Fond graphite et accent menthe"),qsTr("Rubans et couleurs pastel"),qsTr("Ciel nocturne et contours bleus")][tile.index])
        onClicked: mouse=>{ if (!tile.chosen) ui.changeTheme(tile,tile.index,mouse) }
    }
}
