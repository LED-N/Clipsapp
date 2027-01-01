import QtQuick

Rectangle {
    id: field
    property alias text: input.text
    property alias placeholder: placeholder.text
    property alias selectByMouse: input.selectByMouse
    property alias lengthLimit: input.maximumLength
    property alias validator: input.validator
    property alias input: input
    property alias readOnly: input.readOnly
    property alias mono: label.mono
    property alias px: label.px
    property alias align: input.horizontalAlignment
    property real cy: height/2
    property string icon: ""
    property var tip: ""
    property bool invalid: false
    property int padding: 14
    signal accepted()
    signal cancelled()
    property bool handlesEscape: false
    signal edited(string value)
    signal finished()
    function edit() { input.forceActiveFocus(); input.selectAll() }
    y: cy-height/2
    color: ink.pan; radius: ink.radius; implicitHeight: 40
    border.color: invalid ? ink.red : input.activeFocus ? ink.mix(ink.bg,ink.accent,.7) : ink.line
    Glyph { cx: 21; cy: parent.height/2; name: field.icon; tone: ink.sub; d: 17 }
    Txt { id: label; visible: false }
    Txt { id: placeholder; visible: !input.text; tone: ink.muted; x: input.x; width: input.width; cy: field.height/2; px: field.px }
    TextInput {
        id: input
        x: field.icon?41:field.padding; width: parent.width-x-field.padding; height: parent.height
        font.family: field.mono?"Consolas":"Segoe UI"; font.pixelSize: field.px
        clip: true; color: ink.text; selectedTextColor: ink.on; selectionColor: ink.accent
        verticalAlignment: TextInput.AlignVCenter
        selectByMouse: true; activeFocusOnTab: true
        onAccepted: field.accepted()
        Keys.onEscapePressed: event=>{
            event.accepted=field.handlesEscape
            if (event.accepted) field.cancelled()
        }
        onTextEdited: field.edited(text)
        onEditingFinished: field.finished()
        HoverHandler {
            onHoveredChanged: if (hovered && field.tip) ui.hint(field,field.tip); else ui.unhint(field)
        }
    }
}
