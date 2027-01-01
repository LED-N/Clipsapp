import QtQuick

FocusScope {
    id: dialog
    property real panelWidth: 586
    property real panelHeight: 586
    property string title
    property string subtitle
    property bool drawer: false
    property real topOffset: drawer?27:0
    property real titleInset: drawer?34:31
    property real titleY: drawer?58:48
    property real titleSize: drawer?29:25
    property real subtitleSize: 16
    property real headerEnd: 68
    property real slide: 0
    property real lift: 0
    property bool fixedPosition: false
    readonly property bool closing: leave.running
    property bool cancellable: true
    property alias surface: box
    default property alias elements: content.data
    signal rejected()
    function finish() {
        if (closing) return
        if (!drawer || !ink.animate) { ui.closeSheet(); return }
        enter.stop()
        leave.start()
    }
    function dismiss() { if (cancellable && !closing) { rejected(); finish() } }
    focus: true
    Keys.onEscapePressed: dismiss()
    function tab(forward) {
        ui.tabFocus=true
        let first=studio.activeFocusItem || dialog
        let next=first
        let limit=256
        do {
            next=next.nextItemInFocusChain(forward)
            if (!next) return
            let ancestor=next
            while (ancestor && ancestor!==dialog) ancestor=ancestor.parent
            if (ancestor===dialog && next.visible && next.enabled && next.activeFocusOnTab) {
                next.forceActiveFocus(forward?Qt.TabFocusReason:Qt.BacktabFocusReason)
                return
            }
        } while (next!==first && next!==dialog && --limit>0)
    }
    Keys.onTabPressed: tab(true)
    Keys.onBacktabPressed: tab(false)
    property Item layerItem: Item {
        parent: dialog
        anchors.fill: parent
        Rectangle { anchors.fill: parent; color: dialog.drawer?"#ba04040b":"#ba05050b" }
        MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onClicked: dialog.dismiss(); onWheel: wheel=>wheel.accepted=true }
        Panel {
            id: box
            x: dialog.drawer ? parent.width-width-49+dialog.slide : (parent.width-width)/2
            y: (parent.height-height)/2+Math.min(dialog.topOffset,(parent.height-height)/2-12)+dialog.lift
            width: Math.min(dialog.width-48,dialog.panelWidth)
            height: Math.min(dialog.height-48,dialog.panelHeight)
            fill: dialog.drawer?ink.pan:ink.soft
            radius: dialog.drawer?ink.panel:21; border.color: ink.border
            MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons }
            Txt { x: dialog.titleInset; cy: dialog.titleY; text: dialog.title; width: parent.width-x-dialog.headerEnd; px: dialog.titleSize; weight: 700 }
            Txt { x: 32; cy: 96; text: dialog.subtitle; width: parent.width-64; px: dialog.subtitleSize; tone: ink.sub }
            Btn { x: parent.width-62; cy: dialog.titleY-(dialog.drawer?3:0); visible: dialog.cancellable; icon: "x"; glyphSize: dialog.drawer || dialog.titleInset>60?22:18; variant: 3; tip: qsTr("Fermer"); onClicked: dialog.dismiss() }
            Item { id: content; anchors.fill: parent; enabled: !dialog.closing }
        }
        ParallelAnimation {
            id: enter
            running: true
            NumberAnimation { target: dialog; property: "lift"; from: dialog.drawer || dialog.fixedPosition ? 0 : ink.travel(12); to: 0; duration: ink.ms(180); easing.type: Easing.OutCubic }
            NumberAnimation { target: dialog; property: "slide"; from: dialog.drawer ? ink.travel(56) : 0; to: 0; duration: ink.ms(200); easing.type: Easing.OutCubic }
            NumberAnimation { target: dialog; property: "opacity"; from: ink.animate?0:1; to: 1; duration: ink.ms(135) }
        }
        ParallelAnimation {
            id: leave
            NumberAnimation { target: dialog; property: "slide"; to: ink.travel(56); duration: ink.ms(145); easing.type: Easing.InCubic }
            NumberAnimation { target: dialog; property: "opacity"; to: 0; duration: ink.ms(145); easing.type: Easing.InQuad }
            onFinished: ui.drawerClosed(dialog)
        }
    }
}
