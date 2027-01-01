import QtQuick

Rectangle {
    width: 250
    height: parent.height
    gradient: Gradient {
        GradientStop { position: 0; color: ink.mix(ink.bg,ink.accent,.061) }
        GradientStop { position: .5; color: ink.mix(ink.bg,ink.text,.028) }
        GradientStop { position: 1; color: ink.mix(ink.bg,ink.text,.036) }
    }
    Hairline { height: parent.height; x: parent.width-width }
}
