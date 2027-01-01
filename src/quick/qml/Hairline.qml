import QtQuick

// Set only the long dimension. The thin dimension needs at least one
// physical pixel, even on the software renderer at fractional scales.
Rectangle {
    property real localScale: 1
    readonly property real thickness: Math.max(1,1/(ui.scale*localScale*Screen.devicePixelRatio || 1))
    implicitWidth: thickness
    implicitHeight: thickness
    antialiasing: true
    color: ink.line
}
