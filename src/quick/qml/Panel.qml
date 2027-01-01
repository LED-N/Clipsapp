import QtQuick

Rectangle {
    id: panel
    property color fill: ink.soft
    property bool decorate: height>108 && width>235 && fill===ink.soft
    radius: ink.panel
    color: fill
    border.color: decorate && ink.style===2 ? ink.mix(ink.bg,ink.accent,.22) :
                  decorate && ink.style===1 ? ink.mix(ink.soft,ink.accent,.16) : ink.line
    border.width: 1
    gradient: decorate && ink.style===1 ? purple : null
    Gradient {
        id: purple
        GradientStop { position: 0; color: ink.mix(ink.soft,ink.accent,.064) }
        GradientStop { position: 0.52; color: ink.soft }
        GradientStop { position: 1; color: ink.mix(ink.soft,ink.duo,.036) }
    }
    Rectangle { visible: panel.decorate && ink.style===2; x: 19; width: Math.min(48,panel.width*.15); height: 1.6; radius: 1; color: ink.mix(ink.bg,ink.accent,.55) }
}
