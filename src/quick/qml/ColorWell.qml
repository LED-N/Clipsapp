import QtQuick

Btn {
    id: well
    property string label
    property string channel
    property color swatch: ink.palette[channel]||"transparent"
    text: "#"+ink.hex(swatch).toUpperCase()
    alignLeft: true; inset: 43; mono: true; weight: 600
    tip: qsTr("Modifier ")+label.toLowerCase()
    onClicked: ui.openSheet("ColorPanel",{title:label,channel:channel,original:swatch})
    Rectangle { x: 11; y: (parent.height-22)/2; width: 22; height: 22; radius: 6; color: well.swatch; border.color: ink.border }
    Glyph { cx: parent.width-19; cy: parent.height/2; name: "edit"; tone: ink.sub; d: 15 }
}
