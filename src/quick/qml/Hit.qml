import QtQuick

MouseArea {
    id: area
    property var tip: ""
    property bool keyboard: true
    property bool hover: containsMouse && enabled
    property string accessible: typeof tip==="string" ? tip : tip?.title || ""
    anchors.fill: parent
    hoverEnabled: true
    activeFocusOnTab: enabled && keyboard
    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    Accessible.role: Accessible.Button
    Accessible.name: accessible
    Accessible.onPressAction: clicked(null)
    Keys.onShortcutOverride: event=>{
        if (activeFocus && keyboard && ui.tabFocus && (event.key===Qt.Key_Space || event.key===Qt.Key_Return || event.key===Qt.Key_Enter))
            event.accepted=true
    }
    Keys.onSpacePressed: clicked(null)
    Keys.onReturnPressed: clicked(null)
    Keys.onEnterPressed: clicked(null)
    onContainsMouseChanged: {
        if (containsMouse && tip) ui.hint(area,tip)
        else ui.unhint(area)
    }
    onTipChanged: if (hover && !pressed) ui.refreshHint(area,tip)
    onPressedChanged: if (pressed) ui.unhint(area)
    onVisibleChanged: if (!visible) ui.unhint(area)
    Rectangle {
        anchors.fill: parent
        anchors.margins: -2
        radius: ink.radius+2
        color: "transparent"
        border.width: 1.5
        border.color: ink.accent
        visible: area.activeFocus && ui.tabFocus
    }
}
