import QtQuick

Item {
    id: row
    property string label
    property string value
    property real cy: height/2
    property var check
    property var tip: ""
    property color tone: ink.text
    property int inset: 23
    signal flipped(bool checked)
    x: inset; y: cy-height/2; height: 38; width: parent.width-2*inset
    Txt { id: name; cy: parent.height/2; text: row.label; weight: 500; tone: ink.sub }
    Txt { visible: !!row.value; x: name.width+10; width: Math.max(0,row.width-x); horizontalAlignment: Text.AlignRight; elide: Text.ElideMiddle; cy: parent.height/2; text: row.value; weight: 600; tone: row.tone }
    Toggle { cx: row.width-23; cy: parent.height/2; tip: row.tip || row.label; visible: row.check!==undefined; checked: !!row.check; onFlipped: val=>row.flipped(val) }
    HoverHandler { enabled: !!row.tip && row.check===undefined; onHoveredChanged: if (hovered) ui.hint(row,row.tip); else ui.unhint(row) }
}
