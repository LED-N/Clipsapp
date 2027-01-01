import QtQuick

Panel {
    id: group
    property string icon
    property string title
    property int fontSize: 21
    property real header: 79
    Glyph { cx: 35; cy: group.header/2; name: group.icon; d: 21; tone: ink.accent }
    Txt { x: 61; cy: group.header/2; px: group.fontSize; weight: 650; text: group.title; width: parent.width-81 }
    Hairline { localScale: group.parent?.parent?.scale || 1; x: 22; y: group.header; width: parent.width-44 }
}
